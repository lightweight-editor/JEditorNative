#include "core/HttpMessage.h"
#include "core/McpProtocol.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QStatusBar>
#include <QTemporaryDir>

#include <QJsonDocument>
#include <QProcess>
#include <QTcpSocket>
#include <QtTest>

namespace {

const QByteArray kToken(64, 'a');

QByteArray post(const QJsonObject& body, const QByteArray& token = kToken, const QByteArray& extra = {}) {
    const QByteArray json = QJsonDocument(body).toJson(QJsonDocument::Compact);
    return "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nAuthorization: Bearer " + token + "\r\nContent-Type: application/json\r\n"
           + extra + "Content-Length: " + QByteArray::number(json.size()) + "\r\n\r\n" + json;
}

QJsonObject request(const char* method, int id = 1, const QJsonObject& params = {}) {
    return {{"jsonrpc", "2.0"}, {"id", id}, {"method", QLatin1String(method)}, {"params", params}};
}

// 送一個 HTTP 請求並讀到連線關閉 / Send one HTTP request and read until the connection closes.
QByteArray exchange(quint16 port, const QByteArray& raw) {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port);
    if (!socket.waitForConnected(5000)) {
        return {};
    }
    socket.write(raw);
    QByteArray response;
    while (socket.state() == QAbstractSocket::ConnectedState && socket.waitForReadyRead(10000)) {
        response += socket.readAll();
    }
    return response + socket.readAll();
}

QJsonObject jsonBody(const QByteArray& response) {
    return QJsonDocument::fromJson(response.mid(response.indexOf("\r\n\r\n") + 4)).object();
}

}  // namespace

class TestMcp : public QObject {
    Q_OBJECT

private slots:
    void httpRequestsAreParsedWithinLimits() {
        const auto complete = je::parseHttpRequest("POST /mcp HTTP/1.1\r\nContent-Length: 2\r\nX-A: b\r\n\r\n{}");
        QCOMPARE(complete.state, je::HttpParse::State::Complete);
        QCOMPARE(complete.request.method, QByteArray("POST"));
        QCOMPARE(complete.request.headers.value("x-a"), QByteArray("b"));
        QCOMPARE(complete.request.body, QByteArray("{}"));
        QCOMPARE(je::parseHttpRequest("POST /mcp HTTP/1.1\r\nContent-Length: 5\r\n\r\n{}").state, je::HttpParse::State::Incomplete);
        QCOMPARE(je::parseHttpRequest("POST /mcp HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n").state, je::HttpParse::State::Invalid);
        QCOMPARE(je::parseHttpRequest("POST /mcp HTTP/1.1\r\nA: 1\r\nA: 2\r\n\r\n").state, je::HttpParse::State::Invalid);
        QCOMPARE(je::parseHttpRequest("garbage\r\n\r\n").state, je::HttpParse::State::Invalid);
        QCOMPARE(je::parseHttpRequest("POST /mcp HTTP/1.1\r\nContent-Length: 99999999\r\n\r\n").state, je::HttpParse::State::TooLarge);
        QCOMPARE(je::parseHttpRequest(QByteArray(je::kMaxHttpHeader + 1, 'x')).state, je::HttpParse::State::TooLarge);
        QVERIFY(je::httpResponse(202, "Accepted", {}, {}).startsWith("HTTP/1.1 202 Accepted\r\n"));
    }

    void protocolAnswersLocallyAndForwardsToolCalls() {
        const auto initialize = je::handleMcpMessage(request("initialize", 1, {{"protocolVersion", "2025-03-26"}}));
        QCOMPARE(initialize.kind, je::McpDecision::Kind::Reply);
        QCOMPARE(initialize.reply.value("result").toObject().value("protocolVersion").toString(), QString("2025-03-26"));
        const auto future = je::handleMcpMessage(request("initialize", 1, {{"protocolVersion", "2099-01-01"}}));
        QCOMPARE(future.reply.value("result").toObject().value("protocolVersion").toString(), QString("2025-11-25"));
        QCOMPARE(je::handleMcpMessage(QJsonObject{{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}).kind,
                 je::McpDecision::Kind::Accepted);
        QCOMPARE(je::handleMcpMessage(request("tools/list")).reply.value("result").toObject().value("tools").toArray().size(),
                 je::mcpTools().size());
        const auto call = je::handleMcpMessage(request("tools/call", 7, {{"name", "read_file"}, {"arguments", QJsonObject{{"path", "a.py"}}}}));
        QCOMPARE(call.kind, je::McpDecision::Kind::Forward);
        QCOMPARE(call.id.toInt(), 7);
        QCOMPARE(call.arguments.value("path").toString(), QString("a.py"));
        QCOMPARE(je::handleMcpMessage(request("tools/call", 8, {{"name", "rm_rf"}})).reply.value("error").toObject().value("code").toInt(), -32602);
        QCOMPARE(je::handleMcpMessage(request("resources/list")).reply.value("error").toObject().value("code").toInt(), -32601);
        QCOMPARE(je::handleMcpMessage(QJsonValue(5)).reply.value("error").toObject().value("code").toInt(), -32600);
        QVERIFY(je::allowedMcpOrigin({}));
        QVERIFY(je::allowedMcpOrigin("http://localhost:6274"));
        QVERIFY(je::allowedMcpOrigin("http://127.0.0.1"));
        QVERIFY(!je::allowedMcpOrigin("https://evil.example"));
        QVERIFY(!je::allowedMcpOrigin("http://localhost.evil.example"));
    }

    void helperServesHttpAndRelaysToolCalls() {
        QProcess helper;
        helper.start(QStringLiteral(JEDITOR_MCP_HELPER));
        QVERIFY(helper.waitForStarted());
        helper.write("{\"port\":0,\"token\":\"" + kToken + "\"}\n");
        QTRY_VERIFY(helper.canReadLine());
        const quint16 port = static_cast<quint16>(QJsonDocument::fromJson(helper.readLine()).object().value("listening").toInt());
        QVERIFY(port > 0);
        const QByteArray initialized = exchange(port, post(request("initialize", 1, {{"protocolVersion", "2025-06-18"}})));
        QVERIFY(initialized.startsWith("HTTP/1.1 200"));
        QCOMPARE(jsonBody(initialized).value("result").toObject().value("serverInfo").toObject().value("name").toString(),
                 QString("jeditor-native"));
        QVERIFY(exchange(port, post(request("ping"), QByteArray(64, 'b'))).startsWith("HTTP/1.1 401"));
        QVERIFY(exchange(port, post(request("ping"), kToken, "Origin: https://evil.example\r\n")).startsWith("HTTP/1.1 403"));
        QVERIFY(exchange(port, "GET /mcp HTTP/1.1\r\nAuthorization: Bearer " + kToken + "\r\n\r\n").startsWith("HTTP/1.1 405"));
        QVERIFY(exchange(port, post(QJsonObject{{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}})).startsWith("HTTP/1.1 202"));
        // 工具呼叫：輔助程式轉給「編輯器」（這個測試），回覆後才送出 HTTP 回應
        // A tool call: the helper forwards it to the "editor", this test, and answers HTTP only after the reply.
        QTcpSocket socket;
        socket.connectToHost(QHostAddress::LocalHost, port);
        QVERIFY(socket.waitForConnected(5000));
        socket.write(post(request("tools/call", 9, {{"name", "get_open_files"}, {"arguments", QJsonObject{}}})));
        QTRY_VERIFY(helper.canReadLine());
        const QJsonObject call = QJsonDocument::fromJson(helper.readLine()).object();
        QCOMPARE(call.value("tool").toString(), QString("get_open_files"));
        helper.write(QJsonDocument(QJsonObject{{"call", call.value("call")}, {"result", je::mcpTextResult("* main.py")}})
                         .toJson(QJsonDocument::Compact) + '\n');
        // 下面的 waitForReadyRead 只等 socket；Unix 的 QProcess 要事件迴圈或這裡才會把 stdin 寫出去
        // The waitForReadyRead below waits on the socket only; on Unix QProcess flushes stdin from the event loop
        // or from here. On Windows the write is already done, so the result does not matter.
        helper.waitForBytesWritten(5000);
        QByteArray response;
        while (socket.state() == QAbstractSocket::ConnectedState && socket.waitForReadyRead(10000)) {
            response += socket.readAll();
        }
        const QJsonObject result = jsonBody(response + socket.readAll()).value("result").toObject();
        QCOMPARE(result.value("content").toArray().first().toObject().value("text").toString(), QString("* main.py"));
        helper.closeWriteChannel();
        QVERIFY(helper.waitForFinished(5000));
    }

    void windowAnswersToolsForTheOpenProject() {
        QTemporaryDir dir;
        QFile file(dir.filePath("main.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("print('on disk')\n");
        file.close();
        je::MainWindow window;
        window.startWith(QDir::cleanPath(dir.path()));
        auto* editor = window.openFile(QDir::cleanPath(dir.filePath("main.py")));
        QVERIFY(editor);
        editor->insertPlainText("# unsaved\n");
        QAction* run = nullptr;
        QAction* copy = nullptr;
        for (auto* action : window.findChildren<QAction*>()) {
            run = action->text() == "Run MCP Server" ? action : run;
            copy = action->text() == "Copy Client Configuration" ? action : copy;
        }
        QVERIFY(run && copy);
        run->setChecked(true);
        QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains("MCP server running"), 10000);
        copy->trigger();
        const QJsonObject config = QJsonDocument::fromJson(QGuiApplication::clipboard()->text().section("\nclaude", 0, 0).toUtf8()).object();
        const QJsonObject server = config.value("mcpServers").toObject().value("jeditor-native").toObject();
        const quint16 port = static_cast<quint16>(QUrl(server.value("url").toString()).port());
        const QByteArray token = server.value("headers").toObject().value("Authorization").toString().mid(7).toLatin1();
        const auto call = [&](const char* tool, const QJsonObject& arguments) {
            QTcpSocket socket;
            socket.connectToHost(QHostAddress::LocalHost, port);
            socket.write(post(request("tools/call", 1, {{"name", QLatin1String(tool)}, {"arguments", arguments}}), token));
            // 等待時要處理事件，編輯器才能回答輔助程式 / Process events while waiting so the editor can answer the helper.
            QByteArray response;
            const bool closed = QTest::qWaitFor([&] {
                response += socket.readAll();
                return socket.state() == QAbstractSocket::UnconnectedState;
            }, 10000);
            response += socket.readAll();
            if (!closed) {
                return QString();
            }
            return jsonBody(response).value("result").toObject().value("content").toArray().first().toObject().value("text").toString();
        };
        QVERIFY(call("get_open_files", {}).contains("* "));
        QVERIFY(call("read_file", {{"path", "main.py"}}).startsWith("# unsaved"));
        QVERIFY(call("read_file", {{"path", "../outside.txt"}}).contains("outside the project"));
        run->setChecked(false);
        QVERIFY(!run->isChecked());
    }
};

QTEST_MAIN(TestMcp)
#include "test_mcp.moc"
