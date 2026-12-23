#pragma once

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibraryInfo>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>
#include <optional>

#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

namespace remote_fixture {

inline QByteArray content() {
    return QByteArray::fromHex("0048454c4c4f0d0a00ff");
}

inline QString cliName(const QString& command) {
#ifdef Q_OS_WIN
    return command + QStringLiteral(".exe");
#else
    return command;
#endif
}

// 測試期間 PATH 只包含測試程式的副本與 Qt，找不到真實的 SSH 或 Docker。
// Only copies of the test binary and Qt are on PATH. A test cannot fall back to real SSH or Docker.
class Clients {
public:
    bool install() {
        const auto binary = QCoreApplication::applicationFilePath();
        for (const auto& program : {"ssh", "docker"}) {
            if (!QFile::copy(binary, command(program))) {
                return false;
            }
        }
        const auto qt = QLibraryInfo::path(QLibraryInfo::BinariesPath);
        qputenv("PATH", (directory_.path() + QDir::listSeparator() + qt).toLocal8Bit());
        qputenv("JEDITOR_REMOTE_LOG", log().toUtf8());
        return true;
    }

    /// 上傳到「遠端」的檔案內容（mode 為 store 時）/ What was uploaded to the "remote", in mode "store".
    QByteArray uploaded(const QString& path) const {
        QFile file(log() + QStringLiteral(".files/") + QString(path).replace(u'/', u'_'));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    /// 每次遠端執行收到的內容，依序排列 / What each remote run received, in order.
    QList<QJsonObject> runs() const {
        QList<QJsonObject> all;
        QFile file(log() + QStringLiteral(".runs"));
        if (file.open(QIODevice::ReadOnly)) {
            for (const QByteArray& line : file.readAll().split('\n')) {
                if (!line.isEmpty()) {
                    all.append(QJsonDocument::fromJson(line).object());
                }
            }
        }
        return all;
    }

    QString command(const QString& name) const { return directory_.filePath(cliName(name)); }
    QString log() const { return directory_.filePath("actions.txt"); }

    QByteArray actions() const {
        QFile file(log());
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    ~Clients() {
        qputenv("PATH", previousPath_);
        qunsetenv("JEDITOR_REMOTE_LOG");
        qunsetenv("JEDITOR_REMOTE_MODE");
    }

private:
    QTemporaryDir directory_;
    QByteArray previousPath_ = qgetenv("PATH");
};

inline bool isClient() {
    const auto name = QFileInfo(QCoreApplication::applicationFilePath()).baseName();
    return qEnvironmentVariableIsSet("JEDITOR_REMOTE_LOG") && (name == "docker" || name == "ssh");
}

// 遠端開發的鏡像：一個兩檔的專案，fetch 時只回傳存在的檔案 / The remote development mirror: a two-file project;
// fetch returns only the files that exist.
inline QHash<QString, QByteArray> remoteProject() {
    return {{"module.py", content()}, {"src/app.py", "print('app')\n"}};
}

inline QByteArray fetchReply(QJsonObject& response, const QByteArray& mode) {
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly)) {
        return {};
    }
    const auto files = remoteProject();
    QJsonArray entries;
    QByteArray data;
    for (const auto& value : QJsonDocument::fromJson(input.readAll()).array()) {
        const auto path = mode == "escape" ? QStringLiteral("../secret.txt") : value.toString();
        if (!files.contains(path)) {
            entries.append(QJsonObject{{"path", path}, {"error", "missing"}});
            continue;
        }
        const auto bytes = files.value(path);
        const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        entries.append(QJsonObject{{"path", path}, {"size", bytes.size()}, {"sha256", mode == "corrupt" ? QString("bad") : QString::fromLatin1(hash)}});
        data += bytes;
    }
    response.insert("files", entries);
    return data;
}

// 開發板測試與 debugpy 安裝的回覆；mode 為 managed 時模擬系統管理的 Python。
// Replies for the board probe and the debugpy install; mode "managed" mimics a system-managed Python.
inline void boardReply(const QString& action, QJsonObject& response, const QByteArray& mode) {
    if (action == "probe") {
        response.insert("version", "3.11.2");
        response.insert("model", QStringLiteral("Raspberry Pi 4 Model B Rev 1.4\x07"));
        response.insert("machine", "aarch64");
        response.insert("debugpy", false);
        response.insert("pytest", mode != "nopytest");
        response.insert("coverage", false);
        response.insert("root", true);
    } else if (mode == "managed") {
        response.insert("error", "managed");
    } else {
        response.insert("installed", true);
    }
}

inline void append(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (file.open(QIODevice::Append)) {
        file.write(data);
    }
}

// 讀完接在請求後面的執行內容 / Read the run's content that follows the request.
inline std::optional<QJsonObject> readSpec(QFile& input, qint64 size) {
    if (!input.open(stdin, QIODevice::ReadOnly | QIODevice::Unbuffered)) {
        return std::nullopt;
    }
    QByteArray body;
    while (body.size() < size) {
        const auto chunk = input.read(size - body.size());
        if (chunk.isEmpty()) {
            return std::nullopt;
        }
        body += chunk;
    }
    return QJsonDocument::fromJson(body).object();
}

// 執行設定的替身：記下收到的內容，照參數寫出 pytest 或 coverage 會寫的報告，等 collect 來取。
// The stand-in for a configuration run: record what arrived and write the reports pytest or coverage would, for collect.
inline int execute(const QJsonObject& request, QFile& output, const QByteArray& mode) {
    const QString log = qEnvironmentVariable("JEDITOR_REMOTE_LOG");
    QFile input;
    const auto received = readSpec(input, request.value("size").toInteger());
    if (!received) {
        return 6;
    }
    auto spec = *received;
    const QString root = request.value("root").toString();
    const QString reports = log + QStringLiteral(".reports/") + request.value("token").toString() + u'/';
    const auto arguments = spec.value("args").toVariant().toStringList();
    if (arguments.contains(QStringLiteral("import coverage"))) {
        return mode == "nocoverage" ? 1 : 0;
    }
    spec.insert("venv", request.value("venv"));
    append(log + QStringLiteral(".runs"), QJsonDocument(spec).toJson(QJsonDocument::Compact) + '\n');
    if (arguments.join(u' ').contains(QStringLiteral("--junitxml="))) {
        append(reports + QStringLiteral("results.xml"),
               "<testsuites><testsuite><testcase classname=\"src.test_app\" name=\"test_ok\" file=\"src/test_app.py\" line=\"1\"/>"
               "<testcase classname=\"src.test_app\" name=\"test_bad\" file=\"src/test_app.py\" line=\"3\"><failure message=\"no\">"
               "src/test_app.py:4: AssertionError</failure></testcase></testsuite></testsuites>");
        append(reports + QStringLiteral("results.xml.root"), root.toUtf8());
    } else if (arguments.contains(QStringLiteral("run")) && arguments.contains(QStringLiteral("coverage"))) {
        append(reports + QStringLiteral(".coverage"), "data");
    } else if (arguments.contains(QStringLiteral("json")) && spec.value("files").toObject().contains(".coverage")) {
        append(reports + QStringLiteral("coverage.json"),
               "{\"files\":{\"src/app.py\":{\"executed_lines\":[1],\"missing_lines\":[2],\"summary\":{\"num_statements\":2,"
               "\"covered_lines\":1}},\"" + root.toUtf8() + "/module.py\":{\"executed_lines\":[1],\"summary\":"
               "{\"num_statements\":1,\"covered_lines\":1}}}}");
    }
    output.write("running remotely\n  File \"" + root.toUtf8() + "/src/app.py\", line 1\n");
    output.flush();
    if (mode == "wait") {
        QThread::sleep(30);
    }
    if (mode == "echo") {
        output.write("read " + input.readLine());
    }
    return mode == "exit7" ? 7 : 0;
}

inline QByteArray collectReply(const QJsonObject& request, QJsonObject& response, const QByteArray& mode) {
    const QDir folder(qEnvironmentVariable("JEDITOR_REMOTE_LOG") + QStringLiteral(".reports/") + request.value("token").toString());
    QJsonArray entries;
    QByteArray data;
    for (const QFileInfo& info : folder.entryInfoList(QDir::Files | QDir::Hidden)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const auto bytes = file.readAll();
        const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        entries.append(QJsonObject{{"path", mode == "escape" ? "../" + info.fileName() : info.fileName()}, {"size", bytes.size()},
                                   {"sha256", mode == "corrupt" ? QStringLiteral("bad") : QString::fromLatin1(hash)}});
        data += bytes;
    }
    response.insert("files", entries);
    return data;
}

// 上傳的回覆；store 模式接受任何內容並記下來 / The reply to an upload; mode "store" accepts and records any content.
inline std::optional<QByteArray> uploadedBytes(const QJsonObject& request, const QByteArray& mode) {
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const auto bytes = input.readAll();
    if (mode != "store" && bytes != content()) {
        return std::nullopt;
    }
    const QString path = qEnvironmentVariable("JEDITOR_REMOTE_LOG") + QStringLiteral(".files/")
                         + request.value("path").toString().replace(u'/', u'_');
    QFile::remove(path);
    append(path, bytes);
    return bytes;
}

inline int respond(const QJsonObject& request, QFile& output, const QByteArray& mode) {
    QJsonObject response{{"jeditor", 1}};
    const auto action = request.value("action").toString();
    QByteArray data;
    if (action == "debug") {
        if (request.contains("size")) {
            QFile input;
            const auto spec = readSpec(input, request.value("size").toInteger());
            append(qEnvironmentVariable("JEDITOR_REMOTE_LOG") + QStringLiteral(".runs"),
                   QJsonDocument(spec.value_or(QJsonObject())).toJson(QJsonDocument::Compact) + '\n');
        }
        // 遠端沒有 debugpy 時，轉接程式只在 stderr 說明並結束 / Without debugpy the helper only explains on stderr.
        std::fputs("No module named debugpy for /usr/bin/python3\n", stderr);
        return 3;
    }
    if (action == "exec") {
        return execute(request, output, mode);
    }
    if (action == "run") {
        output.write("remote script is running\n");
        output.write("  File \"/srv/project/../outside.py\", line 2\n");
        output.write("  File \"/srv/project/module.py\", line 2\n");
        return 0;
    }
    if (action == "list") {
        const auto filename = mode == "escape" ? "../secret.txt" : "module.py";
        const QJsonObject file{{"name", filename}, {"directory", false}, {"size", 10}, {"modified", 42}};
        const QJsonObject folder{{"name", "src"}, {"directory", true}, {"size", 4096}, {"modified", 42}};
        response.insert("version", "3.12.0");
        response.insert("entries", QJsonArray{file, folder});
        response.insert("truncated", false);
    } else if (action == "tree") {
        const auto modified = qEnvironmentVariableIntValue("JEDITOR_REMOTE_STAMP");
        QJsonArray files;
        for (const auto& path : {QStringLiteral("module.py"), QStringLiteral("src/app.py")}) {
            files.append(QJsonObject{{"path", mode == "escape" ? "../" + path : path}, {"size", remoteProject().value(path).size()}, {"modified", modified}});
        }
        response.insert("files", files);
        response.insert("truncated", false);
        response.insert("version", "3.12.0");
    } else if (action == "fetch") {
        data = fetchReply(response, mode);
    } else if (action == "collect") {
        data = collectReply(request, response, mode);
    } else if (action == "probe" || action == "install") {
        boardReply(action, response, mode);
    } else if (action == "download" || action == "upload") {
        auto bytes = content();
        if (action == "upload") {
            const auto received = uploadedBytes(request, mode);
            if (!received || mode == "refuse") {
                return 6;
            }
            bytes = *received;
        } else {
            data = bytes;
        }
        const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        response.insert("size", bytes.size());
        response.insert("sha256", mode == "corrupt" ? QStringLiteral("bad") : QString::fromLatin1(hash));
    } else {
        return 7;
    }
    output.write(QJsonDocument(response).toJson(QJsonDocument::Compact));
    output.write("\n");
    output.write(data);
    return 0;
}

inline int clientMain() {
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    // 編輯器可能同時啟動兩個替身（例如遠端語言伺服器與儲存時上傳）；Windows 的附加寫入不是原子的，
    // 兩個程序會寫到同一個位置，所以用鎖檔輪流寫。
    // The editor may start two stand-ins at once (the remote language server and an upload on save); appending is
    // not atomic on Windows, so two processes would write at the same offset. A lock file makes them take turns.
    const QString logPath = qEnvironmentVariable("JEDITOR_REMOTE_LOG");
    QLockFile lock(logPath + QStringLiteral(".lock"));
    QFile log(logPath);
    QFile output;
    if (!lock.lock() || !log.open(QIODevice::Append) || !output.open(stdout, QIODevice::WriteOnly)) {
        return 3;
    }
    const auto args = QCoreApplication::arguments();
    const auto request = QJsonDocument::fromJson(QByteArray::fromBase64(args.last().toLatin1())).object();
    log.write(request.value("action").toString().toUtf8() + '\n');
    log.close();
    lock.unlock();
    const auto mode = qgetenv("JEDITOR_REMOTE_MODE");
    if (mode == "slow") {
        QThread::sleep(10);
    } else if (mode == "delay") {
        QThread::msleep(500);
    } else if (mode == "noisy") {
        output.write(QByteArray(6 * 1024 * 1024, 'X'));
        return 0;
    } else if (mode == "fail") {
        std::fputs("not-for-the-user credentials sentinel", stderr);
        return 3;
    }
    return respond(request, output, mode);
}

}  // namespace remote_fixture
