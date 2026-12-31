// JEditorMcp：編輯器和 AI 用戶端之間的 MCP 橋樑，編輯器本身不載入 QtNetwork。
// 編輯器啟動它時：工具呼叫經 stdout 交給編輯器、由 stdin 取回結果；來源是用戶端那一端的具名管道，以及使用者開啟時的 HTTP
// （只聽 127.0.0.1，需要每次啟動產生的權杖）。AI 用戶端用 --stdio 啟動它時，見 McpRelay。
// JEditorMcp: the MCP bridge between the editor and AI clients, so the editor never loads QtNetwork.
// Started by the editor, it passes tool calls to it on stdout and takes the results from stdin. Calls come from the pipes of
// client ends and, when the user turns it on, from HTTP (127.0.0.1 only, with a token made at each start). Started by an AI
// client with --stdio, see McpRelay.
#include "app/McpRelay.h"
#include "core/AgentSessions.h"
#include "core/AgentLimits.h"
#include "core/HttpMessage.h"
#include "core/LaunchRequest.h"
#include "core/McpProtocol.h"
#include "core/ProjectRoot.h"
#include "core/Settings.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <string>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

constexpr int kCallTimeoutMs = 60000;
constexpr int kTokenChars = 32;
// 編輯器一次最多收 1 MiB 的一行 / The editor takes lines of at most 1 MiB.
constexpr qsizetype kMaxArgumentBytes = 512 * 1024;
constexpr int kParseError = -32700;

void sendToEditor(const QJsonObject& object) {
    const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
    std::fflush(stdout);
}

/// 往編輯器的唯一出口：替每個呼叫編號，並記住使用者允許的權限 / The one way to the editor: it numbers every call and keeps the
/// level the user allows.
class EditorLink final : public QObject {
public:
    using Answer = std::function<void(const QJsonObject& result)>;

    je::McpAccess access() const { return access_; }
    void setAccess(je::McpAccess access) { access_ = access; }

    void call(const QString& tool, const QJsonObject& arguments, Answer answer) {
        const qint64 number = nextCall_++;
        const QJsonObject message{{"call", number}, {"tool", tool}, {"arguments", arguments}};
        if (QJsonDocument(message).toJson(QJsonDocument::Compact).size() > kMaxArgumentBytes) {
            answer(je::mcpTextResult(QStringLiteral("The arguments are too large."), true));
            return;
        }
        pending_.insert(number, std::move(answer));
        sendToEditor(message);
        QTimer::singleShot(kCallTimeoutMs, this, [this, number] {
            finish(number, je::mcpTextResult(QStringLiteral("The editor did not answer in time."), true));
        });
    }

    void finish(qint64 number, const QJsonObject& result) {
        if (const Answer answer = pending_.take(number)) {
            answer(result.isEmpty() ? je::mcpTextResult(QStringLiteral("The editor returned no result."), true) : result);
        }
    }

private:
    QHash<qint64, Answer> pending_;
    qint64 nextCall_ = 1;
    je::McpAccess access_ = je::McpAccess::Off;
};

/// AI 用戶端那一端的管道 / The pipes of client ends.
class PipeClients final : public QObject {
public:
    PipeClients(EditorLink& editor, std::function<void()> changed) : editor_(editor), changed_(std::move(changed)) {}

    bool isEmpty() const { return sockets_.isEmpty(); }

    void join(const QString& pipe) {
        if (!je::isMcpPipeName(pipe)) {
            changed_();
            return;
        }
        auto* socket = new QLocalSocket(this);
        sockets_.append(socket);
        connect(socket, &QLocalSocket::connected, this, [this, socket] {
            greet(socket);
            changed_();
        });
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] { read(socket); });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket] { drop(socket); });
        connect(socket, &QLocalSocket::errorOccurred, this, [this, socket] { drop(socket); });
        socket->connectToServer(pipe);
    }

    void announceAccess() {
        for (QLocalSocket* socket : std::as_const(sockets_)) {
            greet(socket);
        }
    }

    void leave() {
        for (QLocalSocket* socket : QList<QLocalSocket*>(sockets_)) {
            socket->disconnectFromServer();
        }
    }

    int connected() const {
        return static_cast<int>(std::count_if(sockets_.cbegin(), sockets_.cend(), [](const QLocalSocket* socket) { return socket->state() == QLocalSocket::ConnectedState; }));
    }

private:
    static void send(QLocalSocket* socket, const QJsonObject& message) {
        if (socket->state() == QLocalSocket::ConnectedState) {
            socket->write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
        }
    }

    void greet(QLocalSocket* socket) { send(socket, {{"access", je::mcpAccessName(editor_.access())}}); }

    void read(QLocalSocket* socket) {
        while (socket->canReadLine()) {
            const QJsonObject message = QJsonDocument::fromJson(socket->readLine()).object();
            const qint64 number = message.value("call").toInteger();
            editor_.call(message.value("tool").toString(), message.value("arguments").toObject(),
                         [to = QPointer<QLocalSocket>(socket), number](const QJsonObject& result) {
                             if (to) {
                                 send(to, {{"call", number}, {"result", result}});
                             }
                         });
        }
    }

    // 斷線和錯誤會各通知一次 / A lost connection is reported both as a disconnect and as an error.
    void drop(QLocalSocket* socket) {
        if (sockets_.removeOne(socket)) {
            socket->deleteLater();
            changed_();
        }
    }

    EditorLink& editor_;
    std::function<void()> changed_;
    QList<QLocalSocket*> sockets_;
};

class HttpServer final : public QObject {
public:
    explicit HttpServer(EditorLink& editor) : editor_(editor) {
        connect(&server_, &QTcpServer::newConnection, this, &HttpServer::accept);
    }

    bool isListening() const { return server_.isListening(); }

    /// 連接埠被占用時改用空的 / Uses a free port when the chosen one is taken.
    quint16 listen(quint16 port, QByteArray token) {
        close();
        token_ = std::move(token);
        const bool listening = server_.listen(QHostAddress::LocalHost, port) || server_.listen(QHostAddress::LocalHost, 0);
        return listening ? server_.serverPort() : 0;
    }

    void close() {
        server_.close();
        token_.clear();
    }

private:
    void accept() {
        while (QTcpSocket* socket = server_.nextPendingConnection()) {
            // server_ 比 buffers_ 晚解構。把連線交給接收訊號的物件，避免清理時再進入斷線回呼。
            // The server outlives buffers_. Own the socket on the receiver so teardown cannot reenter the disconnect handler.
            socket->setParent(this);
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
            // 斷線時一併丟掉未完成的請求：新連線可能拿到同一個位址，會接著舊的半截請求讀下去
            // Drop any unfinished request on disconnect: a new socket can reuse the address and would otherwise
            // continue the old half-read request.
            connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
                buffers_.remove(socket);
                socket->deleteLater();
            });
        }
    }

    void respond(QTcpSocket* socket, int status, const QByteArray& reason, const QByteArray& body = {},
                 const QList<std::pair<QByteArray, QByteArray>>& headers = {}) {
        const QByteArray type = body.isEmpty() ? QByteArray() : QByteArrayLiteral("application/json");
        socket->write(je::httpResponse(status, reason, type, body, headers));
        socket->disconnectFromHost();
    }

    void respondJson(QTcpSocket* socket, const QJsonObject& object) {
        respond(socket, 200, "OK", QJsonDocument(object).toJson(QJsonDocument::Compact));
    }

    bool authorized(const je::HttpRequest& request) const {
        const QByteArray expected = "Bearer " + token_;
        const QByteArray given = request.headers.value("authorization");
        // 比較雜湊值，耗時與內容無關 / Compare hashes so the time taken does not depend on the content.
        return QCryptographicHash::hash(given, QCryptographicHash::Sha256) == QCryptographicHash::hash(expected, QCryptographicHash::Sha256);
    }

    void read(QTcpSocket* socket) {
        QByteArray& buffer = buffers_[socket];
        buffer += socket->readAll();
        const je::HttpParse parsed = je::parseHttpRequest(buffer);
        if (parsed.state == je::HttpParse::State::Incomplete) {
            return;
        }
        buffers_.remove(socket);
        if (parsed.state != je::HttpParse::State::Complete) {
            respond(socket, parsed.state == je::HttpParse::State::TooLarge ? 413 : 400,
                    parsed.state == je::HttpParse::State::TooLarge ? "Payload Too Large" : "Bad Request");
            return;
        }
        const je::HttpRequest& request = parsed.request;
        if (request.path != "/mcp") {
            respond(socket, 404, "Not Found");
        } else if (!je::allowedMcpOrigin(request.headers.value("origin"))) {
            respond(socket, 403, "Forbidden");
        } else if (!authorized(request)) {
            respond(socket, 401, "Unauthorized", {}, {{"WWW-Authenticate", "Bearer"}});
        } else if (request.method != "POST") {
            respond(socket, 405, "Method Not Allowed", {}, {{"Allow", "POST"}});
        } else {
            handle(socket, request.body);
        }
    }

    void handle(QTcpSocket* socket, const QByteArray& body) {
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(body, &error);
        if (error.error != QJsonParseError::NoError) {
            respondJson(socket, je::mcpError(QJsonValue::Null, kParseError, QStringLiteral("Parse error")));
            return;
        }
        const je::McpDecision decision =
            je::handleMcpMessage(document.isObject() ? QJsonValue(document.object()) : QJsonValue(), editor_.access());
        if (decision.kind == je::McpDecision::Kind::Accepted) {
            respond(socket, 202, "Accepted");
        } else if (decision.kind == je::McpDecision::Kind::Reply) {
            respondJson(socket, decision.reply);
        } else {
            editor_.call(decision.tool, decision.arguments, [this, to = QPointer<QTcpSocket>(socket), id = decision.id](const QJsonObject& result) {
                if (to) {
                    respondJson(to, je::mcpResult(id, result));
                }
            });
        }
    }

    EditorLink& editor_;
    QTcpServer server_;
    QByteArray token_;
    QHash<QTcpSocket*, QByteArray> buffers_;
};

/// 編輯器啟動的那一端：沒有任何用戶端也沒有開 HTTP 時自己結束，不佔記憶體
/// The end that the editor starts. With no client and HTTP off it ends by itself, so it takes no memory.
class EditorSide final : public QObject {
public:
    EditorSide() : pipes_(link_, [this] { clientsChanged(); }), http_(link_) {}

    void receive(const QByteArray& line) {
        // 已經決定結束就不再接受；編輯器沒收到確認，會交給下一個輔助程式
        // Nothing is taken once the end is decided. Without a confirmation the editor gives the request to the next helper.
        if (ending_) {
            return;
        }
        const QJsonObject message = QJsonDocument::fromJson(line).object();
        if (message.contains("call")) {
            link_.finish(message.value("call").toInteger(), message.value("result").toObject());
        } else if (message.contains("access")) {
            link_.setAccess(je::mcpAccessFromName(message.value("access").toString()));
            pipes_.announceAccess();
        } else if (message.contains("join")) {
            const QString pipe = message.value("join").toString();
            sendToEditor({{"joined", pipe}});
            pipes_.join(pipe);
        } else if (message.contains("leave")) {
            pipes_.leave();
        } else if (message.contains("port")) {
            serveHttp(message.value("port").toInt(), message.value("token").toString().toLatin1());
        }
    }

private:
    void serveHttp(int port, const QByteArray& token) {
        if (port < 0) {
            http_.close();
            endIfUnused();
            return;
        }
        const quint16 actual = token.size() < kTokenChars ? quint16{0} : http_.listen(static_cast<quint16>(port), token);
        sendToEditor(actual != 0 ? QJsonObject{{"listening", actual}} : QJsonObject{{"error", "listen"}});
        endIfUnused();
    }

    void clientsChanged() {
        sendToEditor({{"clients", pipes_.connected()}});
        endIfUnused();
    }

    void endIfUnused() {
        if (pipes_.isEmpty() && !http_.isListening()) {
            ending_ = true;
            QCoreApplication::exit(0);
        }
    }

    EditorLink link_;
    PipeClients pipes_;
    HttpServer http_;
    bool ending_ = false;
};

/// 在另一個執行緒讀 stdin，每一行交給主執行緒；讀完表示另一端結束了
/// Reads stdin on another thread and hands every line to the main one. The end of input means that the other side has gone.
template <typename Receiver>
void readInput(Receiver& receiver) {
    std::thread([&receiver] {
        std::string line;
        while (std::getline(std::cin, line)) {
            QMetaObject::invokeMethod(&receiver, [&receiver, data = QByteArray::fromStdString(line)] { receiver.receive(data); }, Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(qApp, [] { QCoreApplication::exit(0); }, Qt::QueuedConnection);
    }).detach();
}

int runClientSide(const QStringList& arguments) {
    const qsizetype given = arguments.indexOf(QStringLiteral("--project"));
    const QString folder = given >= 0 ? arguments.value(given + 1) : QDir::currentPath();
    je::McpRelay relay(je::findProjectRoot(QDir::cleanPath(QFileInfo(folder).absoluteFilePath())), arguments.contains(QStringLiteral("--start-editor")));
    if (!relay.listen()) {
        std::fputs("JEditorMcp could not create its pipe.\n", stderr);
        return 1;
    }
    readInput(relay);
    return QCoreApplication::exec();
}

int runEditorSide() {
    EditorSide editor;
    readInput(editor);
    return QCoreApplication::exec();
}

/// 直接結束行程。讀 stdin 的執行緒還握著它的鎖在等下一行，而 Linux 的 exit() 會等那個鎖，永遠結束不了
/// Ends the process at once. The thread that reads stdin still holds its lock while it waits for the next line, and exit() on Linux waits
/// for that lock, so it would never end.
[[noreturn]] int finish(int code) {
    std::fflush(stdout);
    std::_Exit(code);
}

/// 代理的 hook：把標準輸入的事件記下來。不輸出任何東西，也一律成功，才不會影響代理
/// An agent's hook: record the event on standard input. It prints nothing and always succeeds, so it cannot affect the agent.
int runAgentEvent(const QString& agent) {
    QFile input;
    if (input.open(stdin, QIODevice::ReadOnly)) {
        je::recordAgentEvent(QDir(je::configDirectory()).filePath(QStringLiteral("agents")), input.readAll(), agent, qEnvironmentVariable(je::kAgentTerminalVariable));
    }
    return 0;
}

/// Claude Code 的狀態列：記下訂閱額度。後面還有別的指令時，把收到的資料原樣交下去
/// Claude Code's status line: keep the subscription's limits. When another command follows, hand on what came in unchanged.
int runClaudeLimits(bool passOn) {
    QFile input;
    if (!input.open(stdin, QIODevice::ReadOnly)) {
        return 0;
    }
    const QByteArray json = input.readAll();
    if (passOn) {
        std::fwrite(json.constData(), 1, static_cast<std::size_t>(json.size()), stdout);
        std::fflush(stdout);
    }
    je::recordClaudeLimits(QDir(je::configDirectory()).filePath(QLatin1StringView(je::kClaudeLimitsFile)), json);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    QCoreApplication app(argc, argv);
    const QStringList arguments = QCoreApplication::arguments();
    if (arguments.contains(QStringLiteral("--stdio"))) {
        return finish(runClientSide(arguments));
    }
    if (const qsizetype at = arguments.indexOf(QStringLiteral("--agent-event")); at > 0) {
        return runAgentEvent(arguments.value(at + 1));
    }
    if (arguments.contains(QStringLiteral("--claude-limits"))) {
        return runClaudeLimits(arguments.contains(QStringLiteral("--pass-on")));
    }
    return finish(runEditorSide());
}
