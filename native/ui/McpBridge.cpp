#include "ui/McpBridge.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRandomGenerator>
#include <QTimer>

#include <array>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <QFile>

#include <dlfcn.h>
#endif

namespace je {

namespace {

constexpr int kTokenWords = 8;
constexpr int kStopTimeoutMs = 2000;
constexpr qsizetype kMaxLine = 1024 * 1024;

// 輔助程式和這個模組放在一起；用 python -m 啟動時，應用程式目錄是 Python 的
// The helper sits beside this module. Under python -m the application directory is Python's own.
QString moduleDirectory() {
#ifdef Q_OS_WIN
    HMODULE module = nullptr;
    const auto flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    std::array<wchar_t, MAX_PATH> path{};
    if (GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&moduleDirectory), &module)
        && GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size())) > 0) {
        return QFileInfo(QString::fromWCharArray(path.data())).absolutePath();
    }
#else
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(&moduleDirectory), &info) != 0 && info.dli_fname != nullptr) {
        return QFileInfo(QFile::decodeName(info.dli_fname)).absolutePath();
    }
#endif
    return QCoreApplication::applicationDirPath();
}

}  // namespace

McpBridge::McpBridge(Tool tool, QObject* parent, QString helper) : QObject(parent), tool_(std::move(tool)), helper_(std::move(helper)) {}

McpBridge::~McpBridge() {
    stop();
}

QString McpBridge::helperPath(const QString& program) {
#ifdef Q_OS_WIN
    const QString& name = program;
#else
    // 呼叫端用 Windows 的檔名；其他平台的執行檔沒有 .exe / Callers give the Windows name; elsewhere there is no .exe.
    constexpr QLatin1StringView kWindowsSuffix(".exe");
    const QString name = program.endsWith(kWindowsSuffix) ? program.chopped(kWindowsSuffix.size()) : program;
#endif
    for (const QString& folder : {moduleDirectory(), QCoreApplication::applicationDirPath()}) {
        const QString path = folder + u'/' + name;
        if (QFileInfo(path).isExecutable()) {
            return path;
        }
    }
    return {};
}

bool McpBridge::ensureHelper() {
    if (process_) {
        return true;
    }
    buffer_.clear();
    const QString helper = helper_.isEmpty() ? helperPath() : helper_;
    if (helper.isEmpty()) {
        emit failed(tr("JEditorMcp.exe was not found next to the editor."));
        return false;
    }
    auto* process = new QProcess(this);
    process_ = process;
    process->setProgram(helper);
    process->setStandardErrorFile(QProcess::nullDevice());
    connect(process, &QProcess::readyReadStandardOutput, this, &McpBridge::readOutput);
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        if (process_ == process) {
            helperEnded(status == QProcess::NormalExit && code == 0);
        }
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        // 沒啟動成功的不會發 finished；不在這裡清掉，這個視窗就再也連不上 / One that never started emits no finished. Without clearing it here,
        // this window could never connect again.
        if (error == QProcess::FailedToStart && process_ == process) {
            process->deleteLater();
            helperEnded(false);
            emit failed(tr("The MCP helper could not be started: %1").arg(process->errorString()));
        }
    });
    process->start();
    sendState();
    return process_ == process;
}

void McpBridge::helperEnded(bool unused) {
    process_ = nullptr;
    buffer_.clear();
    port_ = 0;
    clients_ = 0;
    const QStringList joining = std::exchange(joining_, {});
    const std::optional<quint16> port = std::exchange(wantedPort_, {});
    // 最後一個用戶端離開後它自己結束，那時才送到的要求它沒看見。當掉的不重試，免得一直重來
    // It ends by itself once the last client has left and does not see a request that arrives then. After a crash nothing is tried again, or it
    // could go on for ever.
    if (unused) {
        for (const QString& pipe : joining) {
            join(pipe);
        }
        if (port) {
            startHttp(*port);
        }
    }
    emit stateChanged();
}

void McpBridge::send(const QJsonObject& message) {
    if (process_) {
        process_->write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
    }
}

void McpBridge::sendState() {
    send({{"access", mcpAccessName(access_)}});
}

void McpBridge::setAccess(McpAccess access) {
    if (access_ != access) {
        access_ = access;
        sendState();
    }
}

void McpBridge::dropClients() {
    joining_.clear();
    send({{"leave", true}});
}

void McpBridge::join(const QString& pipe) {
    if (ensureHelper()) {
        joining_.append(pipe);
        send({{"join", pipe}});
    }
}

void McpBridge::startHttp(quint16 port) {
    if (!ensureHelper()) {
        return;
    }
    std::array<quint32, kTokenWords> words{};
    QRandomGenerator::system()->fillRange(words.data(), words.size());
    token_ = QByteArray(reinterpret_cast<const char*>(words.data()), static_cast<qsizetype>(sizeof(words))).toHex();
    wantedPort_ = port;
    send({{"port", port}, {"token", QString::fromLatin1(token_)}});
}

void McpBridge::stopHttp() {
    token_.clear();
    wantedPort_.reset();
    port_ = 0;
    send({{"port", -1}});
    emit stateChanged();
}

void McpBridge::stop() {
    if (!process_) {
        return;
    }
    QProcess* process = std::exchange(process_, nullptr);
    process->disconnect(this);
    process->setParent(nullptr);
    if (process->state() == QProcess::NotRunning) {
        // 沒啟動成功的處理程序不會發 finished，直接回收 / One that never started emits no finished.
        process->deleteLater();
    } else {
        process->closeWriteChannel();
        QTimer::singleShot(kStopTimeoutMs, process, &QProcess::kill);
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
    }
    token_.clear();
    joining_.clear();
    wantedPort_.reset();
    // 舊程序剩下的半行不能接到下一次啟動的輸出前面（超量時也不能讓下一次一開始就失敗）。
    // A partial line from the old process must not prefix the next start's output, nor make the next
    // start fail at once after an overflow.
    buffer_.clear();
    port_ = 0;
    clients_ = 0;
    emit stateChanged();
}

void McpBridge::readOutput() {
    buffer_ += process_->readAllStandardOutput();
    if (buffer_.size() > kMaxLine) {
        emit failed(tr("The MCP helper sent too much data and was stopped."));
        stop();
        return;
    }
    qsizetype end = -1;
    while (process_ && (end = buffer_.indexOf('\n')) >= 0) {
        const QByteArray line = buffer_.left(end);
        buffer_.remove(0, end + 1);
        handle(QJsonDocument::fromJson(line).object());
    }
}

void McpBridge::handle(const QJsonObject& message) {
    if (message.contains("joined")) {
        joining_.removeOne(message.value("joined").toString());
    } else if (message.contains("listening")) {
        wantedPort_.reset();
        port_ = static_cast<quint16>(message.value("listening").toInt());
        emit stateChanged();
    } else if (message.contains("clients")) {
        clients_ = message.value("clients").toInt();
        emit stateChanged();
    } else if (message.contains("error")) {
        emit failed(tr("The MCP server could not listen on any port."));
        wantedPort_.reset();
        port_ = 0;
        emit stateChanged();
    } else if (message.contains("call")) {
        const qint64 call = message.value("call").toInteger();
        tool_(message.value("tool").toString(), message.value("arguments").toObject(),
              [process = process_, call](const QJsonObject& result) {
                  if (process) {
                      process->write(QJsonDocument(QJsonObject{{"call", call}, {"result", result}}).toJson(QJsonDocument::Compact) + '\n');
                  }
              });
    }
}

QString McpBridge::clientConfiguration() {
    const QString helper = QDir::toNativeSeparators(helperPath());
    const QJsonObject server{{"command", helper}, {"args", QJsonArray{"--stdio"}}};
    const QJsonObject config{{"mcpServers", QJsonObject{{"jeditor-native", server}}}};
    return QString::fromUtf8(QJsonDocument(config).toJson(QJsonDocument::Indented))
           + QStringLiteral("\nclaude mcp add --scope user jeditor-native -- \"%1\" --stdio\n").arg(helper);
}

QString McpBridge::httpConfiguration() const {
    if (!servesHttp()) {
        return {};
    }
    const QString url = QStringLiteral("http://127.0.0.1:%1/mcp").arg(port_);
    const QString header = QStringLiteral("Bearer ") + QString::fromLatin1(token_);
    const QJsonObject server{{"type", "http"}, {"url", url}, {"headers", QJsonObject{{"Authorization", header}}}};
    const QJsonObject config{{"mcpServers", QJsonObject{{"jeditor-native", server}}}};
    return QString::fromUtf8(QJsonDocument(config).toJson(QJsonDocument::Indented))
           + QStringLiteral("\nclaude mcp add --transport http jeditor-native %1 --header \"Authorization: %2\"\n").arg(url, header);
}

}  // namespace je
