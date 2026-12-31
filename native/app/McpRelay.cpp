#include "app/McpRelay.h"

#include "core/LaunchRequest.h"
#include "core/ProjectRoot.h"
#include "core/Settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>

#include <algorithm>
#include <cstdio>
#include <utility>

namespace je {

namespace {

constexpr int kParseError = -32700;
constexpr int kJoinMs = 10000;
constexpr int kStartEditorMs = 30000;
constexpr int kRetryMs = 250;

void writeClient(const QJsonObject& message) {
    const QByteArray line = QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
    std::fflush(stdout);
}

QString editorProgram() {
#ifdef Q_OS_WIN
    const QString name = QStringLiteral("/JEditorNative.exe");
#else
    const QString name = QStringLiteral("/JEditorNative");
#endif
    const QString path = QCoreApplication::applicationDirPath() + name;
    return QFileInfo(path).isExecutable() ? path : QString();
}

/// 不把家目錄之類的資料夾當成專案打開 / Folders such as the home folder are not opened as a project.
bool looksLikeProject(const QString& folder) {
    const QStringList& markers = projectMarkers();
    return std::any_of(markers.cbegin(), markers.cend(), [&folder](const QString& marker) { return QFileInfo::exists(folder + u'/' + marker); });
}

}  // namespace

McpRelay::McpRelay(QString folder, bool mayStartEditor) : folder_(std::move(folder)), pipe_(newMcpPipeName()), mayStartEditor_(mayStartEditor) {
    server_.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&server_, &QLocalServer::newConnection, this, &McpRelay::accept);
    joinTimer_.setSingleShot(true);
    joinTimer_.setInterval(kJoinMs);
    connect(&joinTimer_, &QTimer::timeout, this, &McpRelay::settle);
    retryTimer_.setSingleShot(true);
    retryTimer_.setInterval(kRetryMs);
    connect(&retryTimer_, &QTimer::timeout, this, &McpRelay::attempt);
}

bool McpRelay::listen() {
    return server_.listen(pipe_);
}

void McpRelay::receive(const QByteArray& line) {
    if (line.trimmed().isEmpty()) {
        return;
    }
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(line, &error);
    if (error.error != QJsonParseError::NoError) {
        writeClient(mcpError(QJsonValue::Null, kParseError, QStringLiteral("Parse error")));
        return;
    }
    const QJsonValue message = document.isObject() ? QJsonValue(document.object()) : QJsonValue();
    const QString method = message.toObject().value("method").toString();
    const bool call = method == QLatin1String("tools/call");
    if (call || method == QLatin1String("tools/list")) {
        // 工具清單依使用者給的權限而定，所以先連上；只有真的要用工具時才替使用者啟動編輯器
        // The list depends on what the user allows, so connect first. The editor is started only when a tool is really used.
        connectThen(call, [this, message] { handle(message); });
    } else {
        handle(message);
    }
}

void McpRelay::handle(const QJsonValue& message) {
    const McpDecision decision = handleMcpMessage(message, ready_ ? access_ : McpAccess::Read, true);
    const bool call = message.toObject().value("method").toString() == QLatin1String("tools/call");
    if (call && !ready_ && !decision.reply.contains("error")) {
        writeClient(mcpResult(message.toObject().value("id"), mcpTextResult(missingWindow(), true)));
    } else if (decision.kind == McpDecision::Kind::Reply) {
        writeClient(decision.reply);
    } else if (decision.kind == McpDecision::Kind::Forward) {
        const qint64 number = nextCall_++;
        pending_.insert(number, decision.id);
        editor_->write(QJsonDocument(QJsonObject{{"call", number}, {"tool", decision.tool}, {"arguments", decision.arguments}}).toJson(QJsonDocument::Compact) + '\n');
    }
}

QString McpRelay::missingWindow() const {
    const QString folder = QDir::toNativeSeparators(folder_);
    if (!mayStartEditor_) {
        return QStringLiteral("%1 is not open in JEditor Native. Ask the user to open it there, then try again.").arg(folder);
    }
    if (!looksLikeProject(folder_)) {
        return QStringLiteral("%1 does not look like a project, so JEditor Native was not started for it.").arg(folder);
    }
    return QStringLiteral("JEditor Native could not be started for %1. Ask the user to open it there, then try again.").arg(folder);
}

void McpRelay::connectThen(bool mayStart, std::function<void()> ready) {
    if (ready_) {
        ready();
        return;
    }
    waiting_.append(std::move(ready));
    startWanted_ = startWanted_ || mayStart;
    if (!connecting_) {
        connecting_ = true;
        startedEditor_ = false;
        attempt();
    }
}

void McpRelay::attempt() {
    if (!connecting_) {
        return;
    }
    LaunchRequest request;
    request.path = folder_;
    request.mcpPipe = pipe_;
    if (ProjectInstance::handOver(QDir(configDirectory()).filePath(QStringLiteral("instances")), request)) {
        joinTimer_.start();
    } else if (startedEditor_ ? !sinceStart_.hasExpired(kStartEditorMs) : startEditor()) {
        retryTimer_.start();
    } else {
        settle();
    }
}

bool McpRelay::startEditor() {
    const QString program = editorProgram();
    if (!mayStartEditor_ || !startWanted_ || program.isEmpty() || !looksLikeProject(folder_)) {
        return false;
    }
    startedEditor_ = QProcess::startDetached(program, {QStringLiteral("--background"), folder_}, folder_);
    sinceStart_.start();
    return startedEditor_;
}

void McpRelay::settle() {
    if (!connecting_) {
        return;
    }
    connecting_ = false;
    startWanted_ = false;
    joinTimer_.stop();
    retryTimer_.stop();
    for (const auto& ready : std::exchange(waiting_, {})) {
        ready();
    }
}

void McpRelay::accept() {
    while (QLocalSocket* socket = server_.nextPendingConnection()) {
        if (editor_) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        // 讓 QObject 先斷開訊號再刪除連線，避免 server_ 解構時回呼已釋放的 pending_。
        // Let QObject disconnect signals before deleting the socket. During server_ teardown pending_ is already gone.
        socket->setParent(this);
        editor_ = socket;
        connect(socket, &QLocalSocket::readyRead, this, &McpRelay::readEditor);
        connect(socket, &QLocalSocket::disconnected, this, &McpRelay::editorLeft);
        readEditor();
    }
}

void McpRelay::readEditor() {
    while (editor_ && editor_->canReadLine()) {
        const QJsonObject message = QJsonDocument::fromJson(editor_->readLine()).object();
        if (message.contains("access")) {
            const McpAccess access = mcpAccessFromName(message.value("access").toString());
            // 用戶端要求過清單之後，權限變了要通知它重讀 / Once the client has a list, tell it to read again when the level changes.
            if (std::exchange(access_, access) != access) {
                writeClient({{"jsonrpc", "2.0"}, {"method", "notifications/tools/list_changed"}});
            }
            ready_ = true;
            settle();
        } else if (message.contains("call")) {
            const qint64 number = message.value("call").toInteger();
            if (pending_.contains(number)) {
                writeClient(mcpResult(pending_.take(number), message.value("result").toObject()));
            }
        }
    }
}

void McpRelay::editorLeft() {
    if (editor_) {
        editor_->deleteLater();
    }
    editor_ = nullptr;
    ready_ = false;
    for (const QJsonValue& id : std::exchange(pending_, {})) {
        writeClient(mcpResult(id, mcpTextResult(QStringLiteral("The editor window was closed before it answered."), true)));
    }
}

}  // namespace je
