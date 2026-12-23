#include "core/RemoteJobs.h"

#include "core/LspTypes.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QProcess>
#include <QPromise>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>
#include <optional>

static QString remoteScript() {
    Q_INIT_RESOURCE(remote);
    QFile source(QStringLiteral(":/remote/RemoteBridge.py"));
    if (!source.open(QIODevice::ReadOnly)) {
        return {};
    }
    // 壓縮後放進命令列，維持在 Windows 命令列長度限制之內；qCompress 前 4 位元組是長度，其後是 zlib 資料流
    // Compressed to stay within the Windows command-line limit. qCompress prefixes a 4-byte length before the zlib stream.
    constexpr int kLengthPrefix = 4;
    constexpr int kBestCompression = 9;
    const QByteArray packed = qCompress(source.readAll(), kBestCompression).mid(kLengthPrefix);
    return QStringLiteral("exec(__import__(\"zlib\").decompress(__import__(\"base64\").b64decode(\"%1\")))")
        .arg(QString::fromLatin1(packed.toBase64()));
}

namespace je {

namespace {

using Action = RemoteRequest::Action;
using Promise = QPromise<RemoteResult>;
constexpr int kClientTimeoutMs = 30000;
constexpr int kCancelIntervalMs = 40;
constexpr int kMaxHeaderBytes = 1024 * 1024;
constexpr int kMaxCommandBytes = 24 * 1024;
constexpr int kMaxArguments = 64;
constexpr int kMaxArgumentLength = 2048;
constexpr int kMaxClientJobs = 2;
// 在樹莓派上用 pip 安裝 debugpy 可能要編譯或慢慢下載，給足時間（遠端的 pip 自己在 9 分鐘時放棄）。
// Installing debugpy with pip on a Raspberry Pi may build or download slowly, so allow plenty of time (the remote pip
// gives up by itself after 9 minutes).
constexpr int kInstallTimeoutMs = 10 * 60 * 1000;
// 報告可能有數十 MB（coverage 的資料檔），慢速連線要給久一點 / Reports, coverage data above all, may take tens of MB
// over a slow link.
constexpr int kCollectTimeoutMs = 3 * 60 * 1000;
constexpr qsizetype kMaxModelChars = 200;
constexpr qsizetype kMaxDetailChars = 4000;

struct LocalFile {
    QString path;
    QByteArray upload;
    QByteArray previousHash;
};

struct Reply {
    QByteArray bytes;
    QString error;
    int code = -1;
};

QString tr(const char* text) {
    return QCoreApplication::translate("RemoteJobs", text);
}

QString invalidReply() {
    return tr("Unexpected response from remote Python.");
}

QString badMapping() {
    return tr("Choose a regular file under the mapped project. Hidden files and links are excluded.");
}

// 容器主機的錯誤寫出實際用的引擎（Docker 或 Podman）/ A container host's error names the engine actually used.
QString clientError(const RemoteHost& host, const QString& program) {
    return host.kind == RemoteHost::Kind::Ssh
               ? tr("SSH failed. Check the saved host key, key authentication and Python path.")
               : tr("%1 failed. Check the local container and Python path.")
                     .arg(containerEngineDisplayName(containerEngineForProgram(program)));
}

QByteArray digest(const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

std::optional<QByteArray> readLocalFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > RemoteRequest::kMaxBytes) {
        return std::nullopt;
    }
    auto bytes = file.read(RemoteRequest::kMaxBytes + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() > RemoteRequest::kMaxBytes || bytes.size() != file.size()) {
        return std::nullopt;
    }
    return bytes;
}

std::optional<QByteArray> localRevision(const QString& path) {
    if (!QFileInfo::exists(path)) {
        return QByteArray();
    }
    if (const auto bytes = readLocalFile(path)) {
        return digest(*bytes);
    }
    return std::nullopt;
}

bool preparesProgram(Action action) {
    return action == Action::Exec || action == Action::DebugExec;
}

// 執行設定的內容經由 stdin 送出：環境變數可能有密碼，不能出現在兩邊的命令列。
// A configuration travels over stdin: its environment may hold passwords, which must not show in either command line.
QString prepareProgram(const RemoteProgram& program, LocalFile& local) {
    static const QRegularExpression token(QStringLiteral(R"(\A[0-9a-f]{32}\z)"));
    if ((!program.program.isEmpty() && !remoteProgramAllowed(program.program))
        || (program.token.isEmpty() ? !program.files.isEmpty() : !token.match(program.token).hasMatch())) {
        return tr("Check the remote interpreter settings for this project.");
    }
    QJsonObject files;
    qint64 total = 0;
    for (const QString& path : program.files) {
        QFile file(path);
        total += file.size();
        if (total > RemoteRequest::kMaxReportBytes || !file.open(QIODevice::ReadOnly)) {
            return tr("The files this run needs could not be read or are too large to send.");
        }
        files.insert(QFileInfo(path).fileName(), QString::fromLatin1(file.readAll().toBase64()));
    }
    QJsonObject environment;
    for (auto it = program.environment.cbegin(); it != program.environment.cend(); ++it) {
        environment.insert(it.key(), it.value());
    }
    QJsonObject spec{{"args", QJsonArray::fromStringList(program.arguments)}, {"cwd", program.workingDirectory},
                     {"env", environment}, {"files", files}};
    if (!program.program.isEmpty()) {
        spec.insert("program", program.program);
    }
    local.upload = QJsonDocument(spec).toJson(QJsonDocument::Compact);
    return {};
}

QString prepare(const RemoteRequest& request, LocalFile& local) {
    const auto& host = request.host;
    const QFileInfo project(host.project);
    if (!host.valid() || !project.isDir() || pathKey(project.canonicalFilePath()) != pathKey(host.project)) {
        return tr("Check the remote interpreter settings for this project.");
    }
    if (request.action == Action::List) {
        return request.path.isEmpty() || remoteRelativePathAllowed(request.path) ? QString() : badMapping();
    }
    if (request.action == Action::Tree || request.action == Action::Probe || request.action == Action::Install
        || request.action == Action::Collect) {
        return request.path.isEmpty() ? QString() : badMapping();
    }
    if (preparesProgram(request.action)) {
        return prepareProgram(request.program, local);
    }
    if (request.action == Action::Fetch) {
        if (!request.path.isEmpty() || request.paths.isEmpty() || request.paths.size() > RemoteRequest::kMaxFetchFiles
            || !std::all_of(request.paths.cbegin(), request.paths.cend(), remoteRelativePathAllowed)) {
            return badMapping();
        }
        local.upload = QJsonDocument(QJsonArray::fromStringList(request.paths)).toJson(QJsonDocument::Compact);
        return {};
    }
    local.path = host.checkedFile(request.path);
    if (local.path.isEmpty()) {
        return badMapping();
    }
    if (request.action == Action::Run || request.action == Action::Debug) {
        const auto suffix = QFileInfo(local.path).suffix().toLower();
        if ((suffix != "py" && suffix != "pyw") || !QFileInfo(local.path).isFile()) {
            return tr("Open a Python file in this project first.");
        }
        const auto invalid = [](const QString& arg) { return arg.contains(QChar::Null) || arg.contains(u'\r') || arg.contains(u'\n'); };
        if (request.arguments.size() > kMaxArguments || request.arguments.join(' ').size() > kMaxArgumentLength
            || std::any_of(request.arguments.cbegin(), request.arguments.cend(), invalid)) {
            return tr("Shorten the script arguments.");
        }
        return {};
    }
    if (request.action == Action::Upload) {
        if (auto bytes = readLocalFile(local.path)) {
            local.upload = std::move(*bytes);
            return {};
        }
    } else if (const auto revision = localRevision(local.path)) {
        local.previousHash = *revision;
        return {};
    }
    return tr("Check file access and the 4 MiB transfer limit.");
}

QString findClient(const RemoteHost& host, const QProcessEnvironment& env) {
    if (host.kind == RemoteHost::Kind::Ssh) {
        return trustedClient(QStringLiteral("ssh"), env, host.project);
    }
    // 和 Docker 分頁用同一個引擎設定 / The same engine setting as the Docker tab.
    const ContainerEngine choice = containerEngineFromKey(openSettings()->value(QLatin1String(kContainerEngineKey)).toString());
    return containerClient(choice, env, host.project);
}

QByteArray payload(const RemoteRequest& request, const QByteArray& upload) {
    QJsonObject json{{"root", request.host.root}, {"path", request.path}};
    // 只給名稱（例如 python3）時，遠端專案的 .venv 優先，和語言伺服器一樣；完整路徑照用。
    // With a bare name such as python3 the remote project's .venv comes first, as for the language server; a full path
    // is used as it is.
    if (!request.host.python.contains(u'/')) {
        json.insert("venv", true);
    }
    switch (request.action) {
    case Action::Exec:
    case Action::DebugExec:
        json.insert("action", request.action == Action::Exec ? QStringLiteral("exec") : QStringLiteral("debug"));
        json.insert("size", upload.size());
        json.insert("token", request.program.token);
        break;
    case Action::Collect:
        json.insert("action", "collect");
        json.insert("token", request.program.token);
        json.insert("skip", QJsonArray::fromStringList(request.program.files));
        break;
    case Action::Run:
    case Action::Debug:
        json.insert("action", request.action == Action::Run ? QStringLiteral("run") : QStringLiteral("debug"));
        json.insert("args", QJsonArray::fromStringList(request.arguments));
        break;
    case Action::Probe:
        json.insert("action", "probe");
        break;
    case Action::Install:
        json.insert("action", "install");
        json.insert("package", request.package);
        break;
    case Action::List:
        json.insert("action", "list");
        break;
    case Action::Upload:
        json.insert("action", "upload");
        json.insert("size", upload.size());
        json.insert("sha256", QString::fromLatin1(digest(upload)));
        break;
    case Action::Download:
        json.insert("action", "download");
        break;
    case Action::Tree:
        json.insert("action", "tree");
        break;
    case Action::Lsp:
        json.insert("action", "lsp");
        json.insert("local", request.host.project);
        break;
    case Action::Fetch:
        json.insert("action", "fetch");
        json.insert("size", upload.size());
        json.insert("sha256", QString::fromLatin1(digest(upload)));
        break;
    }
    return QJsonDocument(json).toJson(QJsonDocument::Compact).toBase64();
}

// 固定的設定檔與轉送都關掉；只有執行網頁框架時，把遠端的一個埠接到本機的同一個埠，而且只聽本機。
// Configuration files and forwardings are off. Only a web framework run forwards one remote port to the same local
// one, listening on this computer alone.
QStringList sshForwarding(int port) {
    if (port <= 0) {
        return {QStringLiteral("-o"), QStringLiteral("ClearAllForwardings=yes")};
    }
    return {QStringLiteral("-L"), QStringLiteral("127.0.0.1:%1:127.0.0.1:%1").arg(port)};
}

QString buildCommand(const RemoteRequest& request, const LocalFile& local, RunCommand& command) {
    static const QString script = remoteScript();
    const auto& host = request.host;
    auto& environment = command.environment;
    environment = QProcessEnvironment::systemEnvironment();
    command.program = findClient(host, environment);
    if (command.program.isEmpty() || script.isEmpty()) {
        return tr("Install the OpenSSH, Docker or Podman client on PATH outside the project.");
    }
    command.workingDirectory = QFileInfo(command.program).absolutePath();
    const QString encoded = QString::fromLatin1(payload(request, local.upload));
    if (script.size() + encoded.size() > kMaxCommandBytes) {
        return tr("Shorten the script arguments.");
    }
    if (host.kind == RemoteHost::Kind::Ssh) {
        environment.insert("SSH_ASKPASS_REQUIRE", "never");
        // SSH 會把命令重新組成文字。固定程式用單引號，參數只含 Base64，檔案內容只走 stdin。
        // SSH rejoins the command as text. Quote the fixed code, encode parameters, and use stdin for file contents.
        command.arguments = QStringList{"-T", "-F", "none", "-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=yes", "-o",
                                        "UpdateHostKeys=no"}
                            + sshForwarding(request.program.forwardedPort)
                            + QStringList{"-o", "ForwardAgent=no", "-o", "PermitLocalCommand=no", "-o", "ConnectTimeout=10",
                                          "-o", "ServerAliveInterval=15", "-o", "ServerAliveCountMax=3", "-p",
                                          QString::number(host.port), "--", host.address, host.python, "-I", "-S", "-c",
                                          u'\'' + script + u'\'', encoded};
    } else {
        environment = localContainerEnvironment();
        const QStringList options = containerHostOptions(host, environment);
        command.arguments = containerExecArguments(containerEngineForProgram(command.program), host.address, options)
                            + QStringList{host.python, "-I", "-S", "-c", script, encoded};
    }
    return {};
}

Reply exchange(const RunCommand& command, const QByteArray& input, qsizetype maxBytes, int timeoutMs, Promise& promise) {
    Reply reply;
    QEventLoop loop;
    QTimer timer;
    QDeadlineTimer deadline(timeoutMs);
    QProcess process;
    process.setWorkingDirectory(command.workingDirectory);
    process.setProcessEnvironment(command.environment);
    process.setStandardErrorFile(QProcess::nullDevice());
    const auto collect = [&] {
        const auto bytes = process.readAllStandardOutput();
        if (reply.bytes.size() + bytes.size() > maxBytes + kMaxHeaderBytes) {
            reply.error = invalidReply();
            process.kill();
        } else {
            reply.bytes.append(bytes);
        }
    };
    QObject::connect(&process, &QProcess::readyReadStandardOutput, &loop, collect);
    QObject::connect(&process, &QProcess::finished, &loop, &QEventLoop::quit);
    QObject::connect(&process, &QProcess::errorOccurred, &loop, [&](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            loop.quit();
        }
    });
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        if (promise.isCanceled() || deadline.hasExpired()) {
            reply.error = tr("Remote request timed out or was canceled.");
            process.kill();
        }
    });
    timer.start(kCancelIntervalMs);
    process.start(command.program, command.arguments);
    if (process.state() != QProcess::NotRunning) {
        process.write(input);
        process.closeWriteChannel();
        loop.exec();
    }
    collect();
    if (process.error() != QProcess::FailedToStart && process.exitStatus() == QProcess::NormalExit) {
        reply.code = process.exitCode();
    }
    return reply;
}

QString errorFromBridge(const QString& code, const QString& package = {}) {
    if (code == "platform") {
        return tr("Use POSIX Python 3 with dir_fd and O_NOFOLLOW.");
    }
    if (code == "size") {
        return tr("Check file access and the 4 MiB transfer limit.");
    }
    if (code == "changed") {
        return tr("A file changed during transfer. Check both versions.");
    }
    if (code == "missing" || code == "denied") {
        return tr("Check the remote directory, file and permissions.");
    }
    if (code == "managed") {
        return tr("This Python is managed by the system, so pip may not install into it. Create a .venv in the remote "
                  "project folder, or on Raspberry Pi OS run \"sudo apt install python3-%1\" on the host, then try again.")
            .arg(package);
    }
    if (code == "pip") {
        return tr("The remote Python has no pip. On Raspberry Pi OS run \"sudo apt install python3-%1\" on the host.").arg(package);
    }
    if (code == "install") {
        return tr("pip could not install %1 on the remote host.").arg(package);
    }
    return badMapping();
}

bool validVersion(const QString& python) {
    static const QRegularExpression version(QStringLiteral(R"(\A[0-9][0-9a-zA-Z.+-]{2,20}\z)"));
    return version.match(python).hasMatch();
}

// 遠端送來的文字只留可列印字元並限制長度 / Keep only printable characters of remote text, within a limit.
QString printable(const QString& text, qsizetype limit, bool keepLines = false) {
    QString result;
    for (const QChar character : QStringView(text).left(limit)) {
        if (character.isPrint() || (keepLines && character == u'\n')) {
            result.append(character);
        }
    }
    return result.trimmed();
}

QString probeListing(const QJsonObject& json, RemoteResult& result) {
    const auto python = json.value("version").toString();
    if (!validVersion(python) || !json.value("debugpy").isBool() || !json.value("root").isBool()) {
        return invalidReply();
    }
    result.pythonVersion = python;
    result.boardModel = printable(json.value("model").toString(), kMaxModelChars);
    result.machine = printable(json.value("machine").toString(), kMaxModelChars);
    result.debugpy = json.value("debugpy").toBool();
    result.pytest = json.value("pytest").toBool();
    result.languageServer = json.value("server").toBool();
    result.rootExists = json.value("root").toBool();
    return {};
}

QString bridgeError(const QJsonObject& json, const QString& package) {
    auto message = errorFromBridge(json.value("error").toString(), package);
    const auto detail = printable(json.value("detail").toString(), kMaxDetailChars, true);
    return detail.isEmpty() ? message : message + QStringLiteral("\n\n") + detail;
}

QString listing(const QJsonObject& json, RemoteResult& result) {
    const auto items = json.value("entries").toArray();
    const auto python = json.value("version").toString();
    if (!json.value("entries").isArray() || items.size() > RemoteRequest::kMaxEntries
        || !json.value("truncated").isBool() || !validVersion(python)) {
        return invalidReply();
    }
    QList<RemoteEntry> entries;
    for (const auto& value : items) {
        const auto obj = value.toObject();
        const auto name = obj.value("name").toString();
        const auto size = obj.value("size").toInteger(-1);
        if (!remoteRelativePathAllowed(name) || name.contains(u'/') || size < 0 || !obj.value("directory").isBool()) {
            return invalidReply();
        }
        entries.append({name, obj.value("directory").toBool(), size, obj.value("modified").toInteger()});
    }
    std::sort(entries.begin(), entries.end(), [](const RemoteEntry& a, const RemoteEntry& b) {
        return a.directory != b.directory ? a.directory : a.name < b.name;
    });
    result.entries = std::move(entries);
    result.pythonVersion = python;
    result.truncated = json.value("truncated").toBool();
    return {};
}

QString treeListing(const QJsonObject& json, RemoteResult& result) {
    const auto items = json.value("files").toArray();
    if (!json.value("files").isArray() || items.size() > RemoteRequest::kMaxTreeFiles || !json.value("truncated").isBool()) {
        return invalidReply();
    }
    QList<RemoteEntry> files;
    for (const auto& value : items) {
        const auto obj = value.toObject();
        const auto path = obj.value("path").toString();
        const auto size = obj.value("size").toInteger(-1);
        if (!remoteRelativePathAllowed(path) || size < 0) {
            return invalidReply();
        }
        files.append({path, false, size, obj.value("modified").toInteger()});
    }
    result.files = std::move(files);
    result.pythonVersion = json.value("version").toString();
    result.truncated = json.value("truncated").toBool();
    return {};
}

// 依標頭的大小切開資料並核對雜湊；只接受請求過的路徑 / Split the data by the header's sizes and check each hash;
// only requested paths are accepted.
QString fetched(const RemoteRequest& request, const QJsonObject& json, const QByteArray& data, RemoteResult& result) {
    const auto items = json.value("files").toArray();
    if (!json.value("files").isArray() || items.size() > request.paths.size()) {
        return invalidReply();
    }
    qsizetype offset = 0;
    for (const auto& value : items) {
        const auto obj = value.toObject();
        FetchedFile file{obj.value("path").toString(), {}, obj.value("error").toString()};
        if (!request.paths.contains(file.path)) {
            return invalidReply();
        }
        if (file.error.isEmpty()) {
            const auto size = obj.value("size").toInteger(-1);
            if (size < 0 || size > RemoteRequest::kMaxBytes || offset + size > data.size()) {
                return invalidReply();
            }
            file.data = data.mid(offset, size);
            offset += size;
            if (obj.value("sha256").toString().toLatin1() != digest(file.data)) {
                return tr("The transferred file failed its size or checksum check.");
            }
        } else {
            file.error = errorFromBridge(file.error);
        }
        result.fetched.append(std::move(file));
    }
    return offset == data.size() ? QString() : invalidReply();
}

// 把一次執行的報告寫進本機的暫存資料夾。名稱由遠端給，只接受不含路徑的簡單檔名。
// Write a run's reports into the local temporary folder. The host names them, so only plain names without a path pass.
QString collected(const RemoteRequest& request, const QJsonObject& json, const QByteArray& data) {
    static const QRegularExpression plain(QStringLiteral(R"(\A[A-Za-z0-9._-]*[A-Za-z0-9_-]\z)"));
    const QDir folder(request.program.directory);
    qsizetype offset = 0;
    for (const auto& value : json.value("files").toArray()) {
        const auto obj = value.toObject();
        const auto name = obj.value("path").toString();
        const auto size = obj.value("size").toInteger(-1);
        if (!plain.match(name).hasMatch() || size < 0 || offset + size > data.size()) {
            return invalidReply();
        }
        const auto bytes = data.mid(offset, size);
        offset += size;
        if (obj.value("sha256").toString().toLatin1() != digest(bytes)) {
            return tr("The transferred file failed its size or checksum check.");
        }
        QSaveFile file(folder.filePath(name));
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            return tr("Cannot save the downloaded file.");
        }
    }
    return json.value("files").isArray() && offset == data.size() ? QString() : invalidReply();
}

QString commitDownload(const RemoteRequest& request, const LocalFile& local, const QByteArray& data, Promise& promise) {
    // 多個視窗可能同時下載到同一個檔案。最後一次比對到 commit 之間不能交錯。
    // Two windows may download the same path. Serialize the final revision check and commit.
    static QMutex commitLock;
    QMutexLocker lock(&commitLock);
    if (request.host.checkedFile(request.path) != local.path) {
        return badMapping();
    }
    QSaveFile file(local.path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) {
        return tr("Cannot save the downloaded file.");
    }
    if (request.host.checkedFile(request.path) != local.path || localRevision(local.path) != local.previousHash
        || promise.isCanceled()) {
        file.cancelWriting();
        return tr("The local file changed. The download was discarded.");
    }
    return file.commit() ? QString() : tr("Cannot save the downloaded file.");
}

QString parseReply(const RemoteRequest& request, const LocalFile& local, const Reply& reply, Promise& promise, RemoteResult& result,
                   const QString& program) {
    if (!reply.error.isEmpty()) {
        return reply.error;
    }
    const auto split = reply.bytes.indexOf('\n');
    if (split < 0 || split > kMaxHeaderBytes) {
        return clientError(request.host, program);
    }
    const auto json = QJsonDocument::fromJson(reply.bytes.left(split)).object();
    if (json.value("jeditor").toInt() != 1) {
        return invalidReply();
    }
    if (json.contains("error")) {
        return bridgeError(json, request.package);
    }
    const bool carriesData = request.action == Action::Download || request.action == Action::Fetch
                             || request.action == Action::Collect;
    if (reply.code != 0 || (!carriesData && reply.bytes.size() != split + 1)) {
        return clientError(request.host, program);
    }
    if (request.action == Action::List) {
        return listing(json, result);
    }
    if (request.action == Action::Tree) {
        return treeListing(json, result);
    }
    if (request.action == Action::Probe) {
        return probeListing(json, result);
    }
    if (request.action == Action::Install) {
        return json.value("installed").toBool() ? QString() : invalidReply();
    }
    if (request.action == Action::Fetch) {
        return fetched(request, json, reply.bytes.mid(split + 1), result);
    }
    if (request.action == Action::Collect) {
        return collected(request, json, reply.bytes.mid(split + 1));
    }
    const bool upload = request.action == Action::Upload;
    const auto bytes = upload ? local.upload : reply.bytes.mid(split + 1);
    if (bytes.size() > RemoteRequest::kMaxBytes || json.value("size").toInteger(-1) != bytes.size()
        || json.value("sha256").toString().toLatin1() != digest(bytes)) {
        return tr("The transferred file failed its size or checksum check.");
    }
    if (!upload) {
        if (const auto error = commitDownload(request, local, bytes, promise); !error.isEmpty()) {
            return error;
        }
    }
    result.transferred = bytes.size();
    return {};
}

qsizetype replyLimit(Action action) {
    return action == Action::Collect ? RemoteRequest::kMaxReportBytes
           : action == Action::Fetch ? RemoteRequest::kMaxFetchBytes
                                     : RemoteRequest::kMaxBytes;
}

int replyTimeout(Action action) {
    return action == Action::Install ? kInstallTimeoutMs : action == Action::Collect ? kCollectTimeoutMs : kClientTimeoutMs;
}

RemoteResult execute(const RemoteRequest& request, Promise& promise) {
    RemoteResult result;
    LocalFile local;
    result.error = prepare(request, local);
    if (!result.error.isEmpty() || promise.isCanceled()) {
        return result;
    }
    RunCommand command;
    result.error = buildCommand(request, local, command);
    if (!result.error.isEmpty() || promise.isCanceled()) {
        return result;
    }
    if (request.action == Action::Run || request.action == Action::Debug || preparesProgram(request.action)) {
        command.input = local.upload;
        result.command = std::move(command);
        return result;
    }
    const auto reply = exchange(command, local.upload, replyLimit(request.action), replyTimeout(request.action), promise);
    if (!promise.isCanceled()) {
        result.error = parseReply(request, local, reply, promise, result, command.program);
    }
    return result;
}

// 永不解構，QApplication 結束時清空並短暫等待（見 core/WorkerPools）
// Never destroyed; drained briefly when QApplication ends (see core/WorkerPools).
QThreadPool* clientPool() {
    static QThreadPool* const pool = createWorkerPool(kMaxClientJobs);
    return pool;
}

}  // namespace

QFuture<RemoteResult> startRemoteRequest(RemoteRequest request) {
    QThreadPool* pool = clientPool();
    return QtConcurrent::run(pool, [request = std::move(request)](Promise& promise) {
        if (!promise.isCanceled()) {
            promise.addResult(execute(request, promise));
        }
    });
}

QStringList remoteLanguageServerCommand(const RemoteHost& host, QString* error, QProcessEnvironment* environment) {
    if (!host.valid()) {
        *error = tr("Check the remote interpreter settings for this project.");
        return {};
    }
    RunCommand command;
    *error = buildCommand({host, Action::Lsp, {}}, {}, command);
    if (environment != nullptr) {
        *environment = command.environment;
    }
    return error->isEmpty() ? QStringList{command.program} + command.arguments : QStringList();
}

QString probeSummary(const RemoteResult& result) {
    QStringList lines;
    auto system = result.boardModel.isEmpty() ? tr("Connected. Python %1").arg(result.pythonVersion)
                                              : tr("Connected to %1. Python %2").arg(result.boardModel, result.pythonVersion);
    if (!result.machine.isEmpty()) {
        system += QStringLiteral(" (%1)").arg(result.machine);
    }
    lines.append(system);
    lines.append(result.debugpy ? tr("debugpy is installed, so remote debugging is ready.")
                                : tr("debugpy is not installed. Debugging on this host offers to install it."));
    if (!result.rootExists) {
        lines.append(tr("The remote project folder does not exist yet. Create it on the host before uploading."));
    }
    return lines.join(u'\n');
}

QJsonObject remoteDebugAttachArguments(const RemoteHost& host) {
    // 中斷點與堆疊用本機路徑，debugpy 依這個對應換成遠端路徑 / Breakpoints and frames use local paths; debugpy
    // translates them with this mapping.
    const QJsonObject mapping{{"localRoot", QDir::toNativeSeparators(host.project)}, {"remoteRoot", host.root}};
    return {{"type", "python"},
            {"request", "attach"},
            {"name", "JEditor Native"},
            {"pathMappings", QJsonArray{mapping}},
            // 遠端是 Linux，不說這邊是 Windows，它就用「/」比對路徑，本機設的中斷點一個也對不上
            // The host runs Linux: unless told this side is Windows it compares paths with "/", and no breakpoint
            // set here ever matches.
#ifdef Q_OS_WIN
            {"clientOS", "windows"},
#else
            {"clientOS", "unix"},
#endif
            {"justMyCode", true},
            {"redirectOutput", true},
            {"showReturnValue", true}};
}

QString findSystemCurl(const QString& project) {
    const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
#ifdef Q_OS_WIN
    const QString system = QDir(environment.value(QStringLiteral("SystemRoot"), QStringLiteral("C:/Windows")))
                               .filePath(QStringLiteral("System32/curl.exe"));
    if (QFileInfo(system).isFile()) {
        return system;
    }
#endif
    return trustedClient(QStringLiteral("curl"), environment, project);
}

QString trustedClient(const QString& name, const QProcessEnvironment& environment, const QString& project) {
    QString program = name;
#ifdef Q_OS_WIN
    program += ".exe";
#endif
    // 編輯器會把目前目錄設為專案。不能讓專案中的同名程式攔截傳輸；沒有專案時只排除相對路徑。
    // The project becomes the current directory. Never resolve a client from there or from a relative PATH
    // entry. Without a project only relative entries are excluded.
    const auto inside = [prefix = pathKey(project) + u'/', any = !project.isEmpty()](const QString& path) {
        return any && pathKey(path).startsWith(prefix);
    };
    const auto paths = environment.value("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
    for (const auto& entry : paths) {
        const auto directory = QDir::fromNativeSeparators(entry);
        if (!QDir::isAbsolutePath(directory) || directory.startsWith("//") || directory.startsWith(u':')) {
            continue;
        }
        const QFileInfo info(QDir(directory).filePath(program));
        if (info.isFile() && info.isExecutable()) {
            const auto absolute = withoutSystemAlias(info.canonicalFilePath());
            if (!absolute.isEmpty() && !inside(absolute) && !inside(info.filePath())) {
                return absolute;
            }
        }
    }
    return {};
}

QString containerClient(ContainerEngine choice, const QProcessEnvironment& environment, const QString& project) {
    for (const QString& name : containerEnginePrograms(choice)) {
        const QString program = trustedClient(name, environment, project);
        if (!program.isEmpty()) {
            return program;
        }
    }
    return {};
}

QStringList containerExecArguments(ContainerEngine engine, const QString& container, const QStringList& options) {
    return containerBaseArguments(engine) + QStringList{QStringLiteral("exec"), QStringLiteral("-i")} + options + QStringList{container};
}

QStringList containerHostOptions(const RemoteHost& host, QProcessEnvironment& environment) {
    QStringList options;
    if (!host.user.isEmpty()) {
        options << QStringLiteral("-u") << host.user;
    }
    return options + passContainerVariables(QStringLiteral("-e"), host.environment, environment);
}

}  // namespace je
