// JEditorMcp：本機 MCP 伺服器。只聽 127.0.0.1，需要每次啟動產生的權杖；工具呼叫經 stdout 交給編輯器、
// 由 stdin 取回結果。編輯器本身不載入 QtNetwork。
// JEditorMcp: the local MCP server. It listens on 127.0.0.1 only and requires a token made at each start.
// Tool calls go to the editor on stdout and results come back on stdin, so the editor never loads QtNetwork.
#include "core/HttpMessage.h"
#include "core/McpProtocol.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QHash>
#include <QJsonDocument>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <cstdio>
#include <iostream>
#include <string>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

constexpr int kCallTimeoutMs = 60000;
constexpr int kInternalError = -32603;
constexpr int kParseError = -32700;

void sendToEditor(const QJsonObject& object) {
    const QByteArray line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stdout);
    std::fflush(stdout);
}

class Server final : public QObject {
public:
    explicit Server(QByteArray token) : token_(std::move(token)) {
        connect(&server_, &QTcpServer::newConnection, this, &Server::accept);
    }

    quint16 listen(quint16 port) {
        return server_.listen(QHostAddress::LocalHost, port) ? server_.serverPort() : 0;
    }

    // 編輯器回覆 {"call":n,"result":{…}} / The editor answers {"call":n,"result":{…}}.
    void editorReply(const QByteArray& line) {
        const QJsonObject reply = QJsonDocument::fromJson(line).object();
        const auto pending = pending_.take(reply.value("call").toInteger());
        if (pending.socket) {
            respondJson(pending.socket, mcpReplyFor(pending.id, reply.value("result").toObject()));
        }
    }

private:
    struct Pending {
        QPointer<QTcpSocket> socket;
        QJsonValue id;
    };

    static QJsonObject mcpReplyFor(const QJsonValue& id, const QJsonObject& result) {
        return result.isEmpty() ? je::mcpError(id, kInternalError, QStringLiteral("The editor returned no result"))
                                : je::mcpResult(id, result);
    }

    void accept() {
        while (QTcpSocket* socket = server_.nextPendingConnection()) {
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
        const je::McpDecision decision = je::handleMcpMessage(document.isObject() ? QJsonValue(document.object()) : QJsonValue());
        if (decision.kind == je::McpDecision::Kind::Accepted) {
            respond(socket, 202, "Accepted");
        } else if (decision.kind == je::McpDecision::Kind::Reply) {
            respondJson(socket, decision.reply);
        } else {
            const qint64 call = nextCall_++;
            pending_.insert(call, {socket, decision.id});
            sendToEditor({{"call", call}, {"tool", decision.tool}, {"arguments", decision.arguments}});
            QTimer::singleShot(kCallTimeoutMs, this, [this, call] {
                const auto pending = pending_.take(call);
                if (pending.socket) {
                    respondJson(pending.socket, je::mcpError(pending.id, kInternalError, QStringLiteral("The editor did not answer in time")));
                }
            });
        }
    }

    QTcpServer server_;
    QByteArray token_;
    QHash<QTcpSocket*, QByteArray> buffers_;
    QHash<qint64, Pending> pending_;
    qint64 nextCall_ = 1;
};

}  // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    QCoreApplication app(argc, argv);
    // 第一行是設定：{"port":埠號,"token":"…"} / The first line is the configuration: {"port":n,"token":"…"}.
    std::string first;
    if (!std::getline(std::cin, first)) {
        return 1;
    }
    const QJsonObject config = QJsonDocument::fromJson(QByteArray::fromStdString(first)).object();
    const QByteArray token = config.value("token").toString().toLatin1();
    if (token.size() < 32) {
        sendToEditor({{"error", "token"}});
        return 1;
    }
    Server server(token);
    const quint16 port = server.listen(static_cast<quint16>(config.value("port").toInt()));
    sendToEditor(port ? QJsonObject{{"listening", port}} : QJsonObject{{"error", "listen"}});
    if (!port) {
        return 1;
    }
    std::thread([&server] {
        std::string line;
        while (std::getline(std::cin, line)) {
            QMetaObject::invokeMethod(&server, [&server, data = QByteArray::fromStdString(line)] { server.editorReply(data); },
                                      Qt::QueuedConnection);
        }
        QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
    }).detach();
    return app.exec();
}
