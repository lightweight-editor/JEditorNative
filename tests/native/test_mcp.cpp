#include "core/HttpMessage.h"
#include "core/LaunchRequest.h"
#include "core/McpProtocol.h"
#include "core/ReviewComments.h"
#include "core/Settings.h"
#include "core/WorktreeOverview.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/McpBridge.h"
#include "ui/NotificationCenter.h"
#include "ui/ReviewPanel.h"

#include "McpClient.h"
#include "McpHttp.h"
#include "RestoreWorkingDirectory.h"

#include <QAction>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QStatusBar>
#include <QTemporaryDir>

#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QToolButton>
#include <QtTest>

#include <cstdio>

#include <algorithm>
#include <memory>

using namespace mcp_fixture;

namespace {

constexpr je::McpAccess kRead = je::McpAccess::Read;

QAction* actionNamed(const je::MainWindow& window, const QString& text) {
    for (auto* action : window.findChildren<QAction*>()) {
        if (action->text() == text) {
            return action;
        }
    }
    return nullptr;
}

// 新專案的意見和可見的差異各自載入，兩者都完成後才能判斷舊意見有沒有跟過去。
// Wait for both the comments and any visible diff before checking the new project for old comments.
void verifyEmptyReview(je::MainWindow& window, je::ReviewCommentStore* store, const QString& oldPath) {
    store->whenLoaded(&window, [] {});
    QTRY_VERIFY(!store->busy());
    if (auto* panel = window.findChild<je::ReviewPanel*>()) {
        QTRY_VERIFY(!panel->isLoading());
    }
    QVERIFY(!store->storagePath().isEmpty() && store->storagePath() != oldPath);
    QVERIFY(store->storageError().isEmpty());
    QVERIFY(store->comments().isEmpty());
    QVERIFY(store->localCopy().isEmpty());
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
        const auto initialize = je::handleMcpMessage(request("initialize", 1, {{"protocolVersion", "2025-03-26"}}), kRead);
        QCOMPARE(initialize.kind, je::McpDecision::Kind::Reply);
        QCOMPARE(initialize.reply.value("result").toObject().value("protocolVersion").toString(), QString("2025-03-26"));
        const auto future = je::handleMcpMessage(request("initialize", 1, {{"protocolVersion", "2099-01-01"}}), kRead);
        QCOMPARE(future.reply.value("result").toObject().value("protocolVersion").toString(), QString("2025-11-25"));
        QCOMPARE(je::handleMcpMessage(QJsonObject{{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}, kRead).kind,
                 je::McpDecision::Kind::Accepted);
        QCOMPARE(je::handleMcpMessage(request("tools/list"), kRead).reply.value("result").toObject().value("tools").toArray().size(),
                 je::mcpTools(kRead).size());
        const auto call = je::handleMcpMessage(request("tools/call", 7, {{"name", "read_file"}, {"arguments", QJsonObject{{"path", "a.py"}}}}), kRead);
        QCOMPARE(call.kind, je::McpDecision::Kind::Forward);
        QCOMPARE(call.id.toInt(), 7);
        QCOMPARE(call.arguments.value("path").toString(), QString("a.py"));
        QCOMPARE(je::handleMcpMessage(request("tools/call", 8, {{"name", "rm_rf"}}), kRead).reply.value("error").toObject().value("code").toInt(), -32602);
        QCOMPARE(je::handleMcpMessage(request("resources/list"), kRead).reply.value("error").toObject().value("code").toInt(), -32601);
        QCOMPARE(je::handleMcpMessage(QJsonValue(5), kRead).reply.value("error").toObject().value("code").toInt(), -32600);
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
        helper.write("{\"access\":\"read\"}\n{\"port\":0,\"token\":\"" + kToken + "\"}\n");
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
        // 編輯器可能在下一個回覆送出前關閉。此時 HTTP 連線仍在等候。
        // The editor may close while an HTTP client is still waiting for the next reply.
        QTcpSocket waiting;
        waiting.connectToHost(QHostAddress::LocalHost, port);
        QVERIFY(waiting.waitForConnected(Client::kStopMs));
        waiting.write(post(request("tools/call", 10, {{"name", "get_open_files"}, {"arguments", QJsonObject{}}})));
        QTRY_VERIFY(helper.canReadLine());
        QCOMPARE(QJsonDocument::fromJson(helper.readLine()).object().value("tool").toString(), QString("get_open_files"));
        helper.closeWriteChannel();
        QVERIFY(helper.waitForFinished(Client::kStopMs));
        QCOMPARE(helper.exitStatus(), QProcess::NormalExit);
        QCOMPARE(helper.exitCode(), 0);
    }

    void windowAnswersToolsForTheOpenProject() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        QFile file(dir.filePath("main.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("print('on disk')\n");
        file.close();
        je::MainWindow window;
        window.startWith(QDir::cleanPath(dir.path()));
        auto* editor = window.openFile(QDir::cleanPath(dir.filePath("main.py")));
        QVERIFY(editor);
        editor->insertPlainText("# unsaved\n");
        QAction* run = actionNamed(window, "Serve over HTTP");
        QAction* copy = actionNamed(window, "Copy HTTP Client Configuration");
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

    void everyClientFindsTheWindowOfItsOwnWorktree() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        const QString main = QDir::cleanPath(dir.filePath("main"));
        // 另一個 worktree 就放在主專案底下，代理工具常這樣做 / The other worktree lies below the main project, as agent tools often do.
        const QString other = main + "/.trees/other";
        writeFile(main + "/.git/HEAD", "ref: refs/heads/main\n");
        writeFile(main + "/main.py", "in main\n");
        writeFile(other + "/.git", "gitdir: " + (main + "/.git/worktrees/other").toUtf8() + "\n");
        writeFile(other + "/main.py", "in other\n");
        writeFile(other + "/pkg/deep.py", "");
        auto first = std::make_unique<je::MainWindow>();
        first->startWith(main);
        Client inMain(main);
        Client inOther(other + "/pkg");
        QCOMPARE(inMain.ask("initialize", {{"protocolVersion", "2025-11-25"}}).value("result").toObject().value("capabilities").toObject()
                     .value("tools").toObject().value("listChanged").toBool(), true);
        QCOMPARE(inMain.call("read_file", {{"path", "main.py"}}), QString("in main\n"));
        // 只開著主專案時，不能替另一個 worktree 回答 / With only the main project open, it must not answer for the other worktree.
        QVERIFY(inOther.call("read_file", {{"path", "main.py"}}).contains("is not open in JEditor Native"));
        QVERIFY(inOther.failed);

        je::MainWindow second;
        second.startWith(other);
        QCOMPARE(inOther.call("read_file", {{"path", "main.py"}}), QString("in other\n"));
        QCOMPARE(inMain.call("read_file", {{"path", "main.py"}}), QString("in main\n"));

        // 編輯器重啟後，同一個用戶端不必重新設定 / After the editor restarts, the same client needs no new setup.
        first.reset();
        QTRY_VERIFY(inMain.call("read_file", {{"path", "main.py"}}).contains("is not open"));
        first = std::make_unique<je::MainWindow>();
        first->startWith(main);
        QCOMPARE(inMain.call("read_file", {{"path", "main.py"}}), QString("in main\n"));
    }

    void theUserDecidesWhatClientsMayDo() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        writeFile(dir.filePath("main.py"), "x = 1\n");
        je::MainWindow window;
        window.startWith(QDir::cleanPath(dir.path()));
        Client client(dir.path());
        const auto tools = [&client] { return client.ask("tools/list").value("result").toObject().value("tools").toArray().size(); };
        QCOMPARE(tools(), je::mcpTools(kRead).size());
        const auto* status = window.findChild<QToolButton*>("McpStatus");
        QVERIFY(status);
        QTRY_VERIFY(status->isVisibleTo(&window));
        QCOMPARE(status->text(), QString("AI: read"));

        actionNamed(window, "No Access")->trigger();
        QCOMPARE(status->text(), QString("AI: no access"));
        QVERIFY(client.call("read_file", {{"path", "main.py"}}).contains("turned off access"));
        QVERIFY(client.failed);
        QCOMPARE(tools(), 0);
        QVERIFY(client.notifications.contains("notifications/tools/list_changed"));

        actionNamed(window, "Read, Run and Change Files")->trigger();
        QTRY_COMPARE(tools(), je::mcpTools(je::McpAccess::Change).size());
        QCOMPARE(client.call("read_file", {{"path", "main.py"}}), QString("x = 1\n"));
        // 權限只屬於這個專案 / The level belongs to this project only.
        QTemporaryDir unrelated;
        const RestoreWorkingDirectory restoreSecond;
        je::MainWindow second;
        second.startWith(QDir::cleanPath(unrelated.path()));
        QVERIFY(actionNamed(second, "Read the Project")->isChecked());
    }

    void leavingProtectsFailedReviewWrites() {
        QTemporaryDir first;
        QTemporaryDir other;
        const RestoreWorkingDirectory restore;
        writeFile(other.filePath("pyproject.toml"), "[project]\nname = 'other'\nversion = '1'\n");
        const QString target = other.filePath("other.py");
        writeFile(target, "print(1)\n");
        je::MainWindow window;
        window.startWith(first.path());
        window.show();
        auto* store = window.findChild<je::ReviewCommentStore*>();
        auto* queue = window.findChild<je::CheckpointQueue*>();
        QVERIFY(store && queue);
        store->whenLoaded(&window, [] {});
        QTRY_VERIFY(!store->storagePath().isEmpty());
        const auto path = store->storagePath();
        writeFile(path, "[]");
        int prompts = 0;
        bool safeDefault = true;
        auto choice = QMessageBox::Cancel;
        QTimer check;
        connect(&check, &QTimer::timeout, &window, [&] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                ++prompts;
                safeDefault &= box->objectName() == "unsavedReviewComments" && box->defaultButton() == box->button(QMessageBox::Cancel);
                if (auto* button = box->button(choice)) button->click();
                else box->reject();
            }
        });
        check.start(5);
        QVERIFY(store->add({.path = "main.py", .line = 1, .text = "Please check"}) > 0);
        QVERIFY(store->busy());
        QVERIFY(!window.close());
        QTRY_COMPARE(prompts, 1);
        QVERIFY(window.isVisible() && !store->localCopy().isEmpty());
        auto* copy = window.findChild<QPushButton*>("reviewCommentsCopyLocal");
        QTRY_VERIFY(copy && copy->isVisible());
        auto* panel = window.findChild<je::ReviewPanel*>();
        QVERIFY(panel);
        QTRY_VERIFY(!panel->isLoading());
        window.startWith(target);
        QCOMPARE(prompts, 2);
        QVERIFY(safeDefault);
        QCOMPARE(queue->project(), first.path());
        QVERIFY(!store->localCopy().isEmpty());
        for (auto* editor : window.findChildren<je::CodeEditor*>()) {
            QVERIFY(editor->filePath() != target);
        }
        choice = QMessageBox::Discard;
        window.startWith(other.path());
        QCOMPARE(prompts, 3);
        check.stop();
        QCOMPARE(queue->project(), other.path());
        QVERIFY(store->localCopy().isEmpty());
        verifyEmptyReview(window, store, path);
        QFile disk(path);
        QVERIFY(disk.open(QIODevice::ReadOnly));
        QCOMPARE(disk.readAll(), QByteArray("[]"));
    }

    void switchingAfterAReviewReplyWaitsForTheLatestWrite() {
        QTemporaryDir first;
        QTemporaryDir other;
        const RestoreWorkingDirectory restore;
        writeFile(other.filePath("pyproject.toml"), "[project]\nname = 'other'\nversion = '1'\n");
        const QString target = other.filePath("other.py");
        writeFile(target, "print(2)\n");
        je::MainWindow window;
        window.startWith(first.path());
        auto* store = window.findChild<je::ReviewCommentStore*>();
        auto* queue = window.findChild<je::CheckpointQueue*>();
        QVERIFY(store && queue);
        store->whenLoaded(&window, [] {});
        QTRY_VERIFY(!store->storagePath().isEmpty());
        const auto path = store->storagePath();
        const int id = store->add({.path = "main.py", .line = 1, .text = "Check"});
        QVERIFY(id > 0);
        bool saved = false;
        store->setHandled(id, true, "Checked", [&](bool ok) { saved = ok; });
        window.startWith(target);
        QVERIFY(saved || queue->project() == first.path());
        QTRY_COMPARE(queue->project(), other.path());
        QVERIFY(saved);
        verifyEmptyReview(window, store, path);
        QFile disk(path);
        QVERIFY(disk.open(QIODevice::ReadOnly));
        QCOMPARE(je::readReviewComments(disk.readAll()).value(0).note, QString("Checked"));
        const auto editors = window.findChildren<je::CodeEditor*>();
        QVERIFY(std::any_of(editors.cbegin(), editors.cend(), [&](auto* editor) { return editor->filePath() == target; }));
    }

    void reviewReplyWaitsForTheSave() {
        const QString path = qEnvironmentVariable("JEDITOR_TEST_COMMENT_LOCK");
        if (!path.isEmpty()) {
            QLockFile lock(path);
            QVERIFY(lock.tryLock(0));
            (void)std::getchar();
            return;
        }
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        writeFile(dir.filePath("main.py"), "x = 1\n");
        je::MainWindow window;
        window.startWith(QDir::cleanPath(dir.path()));
        Client client(dir.path());
        QVERIFY(client.call("get_review_comments").contains("no open review comments"));
        auto* comments = window.findChild<je::ReviewCommentStore*>();
        auto* queue = window.findChild<je::CheckpointQueue*>();
        QVERIFY(comments && queue);
        const int id = comments->add({.path = "main.py", .line = 1, .text = "Check this"});
        QVERIFY(id > 0);
        auto folder = std::make_shared<QString>();
        bool ready = false;
        queue->run(this, [folder](const je::CheckpointStore& store, const QString&) { *folder = store.folder; }, [&ready] { ready = true; });
        QTRY_VERIFY(ready);
        const QString file = *folder + "/comments.json";
        QVERIFY(QFile::exists(file));
        QProcess holder;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("JEDITOR_TEST_COMMENT_LOCK", file + ".lock");
        holder.setProcessEnvironment(env);
        holder.start(QCoreApplication::applicationFilePath(), {"reviewReplyWaitsForTheSave"});
        QVERIFY(holder.waitForStarted());
        QTRY_VERIFY(QFileInfo(file + ".lock").size() > 0);
        const QString result = client.call("resolve_review_comment", {{"id", id}, {"note", "Verified"}});
        const bool failed = client.failed;
        holder.closeWriteChannel();
        QVERIFY(holder.waitForFinished());
        QCOMPARE(holder.exitCode(), 0);
        QVERIFY2(failed && result.contains("could not be saved"), qPrintable(result));
        QVERIFY(!comments->storageError().isEmpty());
        QCOMPARE(je::readReviewComments(comments->localCopy()).value(0).note, QString("Verified"));
        QVERIFY(client.call("get_review_comments").contains("need attention"));
        QVERIFY(client.failed);
        comments->retry();
        QTRY_VERIFY(!comments->busy() && comments->storageError().isEmpty());
        QFile saved(file);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(je::readReviewComments(saved.readAll()).value(0).note, QString("Verified"));
        QVERIFY(client.call("get_review_comments").contains("no open review comments"));
        QVERIFY(!client.failed);
    }

    void lateReviewReplyAfterReopening_data() {
        QTest::addColumn<bool>("keepEarlier");
        QTest::newRow("all retired") << false;
        QTest::newRow("lower number remains") << true;
    }

    void lateReviewReplyAfterReopening() {
        QFETCH(bool, keepEarlier);
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        writeFile(dir.filePath("main.py"), "x = 1\n");
        int retired = 0;
        {
            je::MainWindow window;
            window.startWith(QDir::cleanPath(dir.path()));
            Client client(dir.path());
            QVERIFY(client.call("get_review_comments").contains("no open review comments"));
            auto* store = window.findChild<je::ReviewCommentStore*>();
            QVERIFY(store);
            if (keepEarlier) {
                store->add({.path = "main.py", .line = 1, .text = "Keep this one"});
            }
            store->add({.path = "main.py", .line = 1, .text = "Old instruction"});
            const auto sent = QJsonDocument::fromJson(client.call("get_review_comments").toUtf8()).array();
            QCOMPARE(sent.size(), keepEarlier ? 2 : 1);
            retired = sent.last().toObject().value("id").toInt();
            QVERIFY(retired > 0);
            store->remove(retired);
        }
        je::MainWindow reopened;
        reopened.startWith(QDir::cleanPath(dir.path()));
        Client client(dir.path());
        client.call("get_review_comments");
        auto* store = reopened.findChild<je::ReviewCommentStore*>();
        QVERIFY(store);
        QCOMPARE(store->openCount(), keepEarlier ? 1 : 0);
        store->addFromPullRequest({{.path = "main.py", .line = 1, .text = "New instruction", .source = "pr:7"}});
        const auto answer = client.call("resolve_review_comment", {{"id", retired}, {"note", "Late answer"}});
        QVERIFY2(client.failed && answer.contains("no review comment"), qPrintable(answer));
        QCOMPARE(store->openCount(), keepEarlier ? 2 : 1);
        QVERIFY(store->comments().last().id > retired);
        QVERIFY(store->comments().last().note.isEmpty());
    }

    void twoAgentsKeepTheFirstReply_data() {
        QTest::addColumn<bool>("replay");
        QTest::newRow("same note resent") << true;
        QTest::newRow("different note") << false;
    }

    void twoAgentsKeepTheFirstReply() {
        QFETCH(bool, replay);
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.startWith(dir.path());
        Client first(dir.path());
        Client second(dir.path());
        QVERIFY(first.call("get_review_comments").contains("no open review comments"));
        auto* store = window.findChild<je::ReviewCommentStore*>();
        QVERIFY(store);
        const auto id = store->add({.path = "main.py", .line = 1, .text = "Check the fix"});
        QVERIFY(id > 0);
        const auto pending = first.call("get_review_comments");
        QCOMPARE(second.call("get_review_comments"), pending);
        QSignalSpy handled(store, &je::ReviewCommentStore::handled);
        const QJsonObject sent{{"id", id}, {"note", "Added a regression test"}};
        QVERIFY(first.call("resolve_review_comment", sent).contains("left: 0"));
        const auto other = second.call("resolve_review_comment", replay ? sent : QJsonObject{{"id", id}, {"note", "A different result"}});
        QCOMPARE(second.failed, !replay);
        if (!replay) {
            QVERIFY(other.contains("different reply"));
            QVERIFY(!other.contains(sent.value("note").toString()));
        }
        QCOMPARE(handled.size(), 1);
        QCOMPARE(store->find(id)->note, sent.value("note").toString());
        QFile disk(store->storagePath());
        QVERIFY(disk.open(QIODevice::ReadOnly));
        QCOMPARE(je::readReviewComments(disk.readAll()).value(0).note, store->find(id)->note);
    }

    void staleReplyCannotCloseTheNextReviewRound() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.startWith(dir.path());
        Client first(dir.path());
        Client second(dir.path());
        QVERIFY(first.call("get_review_comments").contains("no open review comments"));
        auto* store = window.findChild<je::ReviewCommentStore*>();
        QVERIFY(store);
        const auto listing = first.ask("tools/list").value("result").toObject().value("tools").toArray();
        QJsonObject schema;
        for (const auto& tool : listing) {
            if (tool.toObject().value("name") == "resolve_review_comment") {
                schema = tool.toObject().value("inputSchema").toObject();
            }
        }
        QCOMPARE(schema.value("properties").toObject().value("reply_revision").toObject().value("type").toString(), QString("string"));
        QVERIFY(!schema.value("required").toArray().contains("reply_revision"));
        const int id = store->add({.path = "main.py", .line = 1, .text = "Check refunds"});
        QVERIFY(id > 0);
        QJsonObject answer{{"id", id}, {"note", "Covered the rounding case"}};
        QVERIFY(first.call("resolve_review_comment", answer).contains("left: 0"));
        for (int round = 0; round < 2; ++round) {
            store->setHandled(id, false);
            const auto result = second.call("resolve_review_comment", answer);
            QVERIFY2(second.failed && result.contains("get_review_comments"), qPrintable(result));
            QCOMPARE(store->openCount(), 1);
            QVERIFY(store->find(id)->note.isEmpty());
            const auto pending = QJsonDocument::fromJson(first.call("get_review_comments").toUtf8()).array();
            QCOMPARE(pending.size(), 1);
            const auto item = pending.first().toObject();
            QCOMPARE(item.value("id").toInt(), id);
            const auto revision = item.value("reply_revision").toString();
            QVERIFY(!revision.isEmpty() && revision != answer.value("reply_revision").toString());
            QFile disk(store->storagePath());
            QVERIFY(disk.open(QIODevice::ReadOnly));
            const auto original = disk.readAll();
            const auto copy = je::readReviewComments(original);
            QCOMPARE(copy, store->comments());
            QCOMPARE(je::serializeReviewComments(copy), original);
            disk.close();
            answer.insert("reply_revision", revision);
            QVERIFY(first.call("resolve_review_comment", answer).contains("left: 0"));
            QVERIFY(!first.failed);
            QCOMPARE(store->openCount(), 0);
        }
    }

    void reviewCommentsUseOnlyAvailableProjectText() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        QVERIFY(QDir(dir.path()).mkdir("project"));
        writeFile(dir.filePath("project/main.py"), "header\nmatch\nalso here\n");
        writeFile(dir.filePath("project/large.py"), "header\nmatch\n" + QByteArray(1024 * 1024, ' '));
        writeFile(dir.filePath("other.py"), "header\nmatch\n");
        const auto root = dir.filePath("project");
        je::MainWindow window;
        window.startWith(root);
        Client client(root);
        QVERIFY(client.call("get_review_comments").contains("no open review comments"));
        auto* store = window.findChild<je::ReviewCommentStore*>();
        QVERIFY(store);
        const auto add = [store](const QString& path, const QString& code) {
            store->add({.path = path, .line = 9, .code = code, .text = "Check the change"});
        };
        add("main.py", "match");
        add("large.py", "match");
        add("../other.py", "match");
        add("missing.py", "");
        add("main.py", "also here");
        const auto rows = QJsonDocument::fromJson(client.call("get_review_comments").toUtf8()).array();
        QCOMPARE(rows.size(), 5);
        QCOMPARE(rows.first().toObject().value("line").toInt(), 2);
        QCOMPARE(rows.last().toObject().value("line").toInt(), 3);
        for (const int i : {1, 2, 3}) {
            const auto item = rows.at(i).toObject();
            QCOMPARE(item.value("line").toInt(), 9);
            QVERIFY(item.value("changed_since").toBool());
        }
    }

    void reviewCommentsAreReadAndAnswered() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        writeFile(dir.filePath("main.py"), "added later\nx = 1\n");
        je::MainWindow window;
        window.startWith(QDir::cleanPath(dir.path()));
        Client client(dir.path());
        QVERIFY(client.call("get_review_comments").contains("no open review comments"));
        je::ReviewComment comment;
        comment.path = "main.py";
        comment.line = 1;
        comment.code = "x = 1";
        comment.text = "Use a better name";
        auto* store = window.findChild<je::ReviewCommentStore*>();
        store->add(comment);
        const QJsonObject read = QJsonDocument::fromJson(client.call("get_review_comments").toUtf8()).array().first().toObject();
        QCOMPARE(read.value("comment").toString(), QString("Use a better name"));
        QCOMPARE(read.value("line").toInt(), 2);
        QVERIFY(client.call("resolve_review_comment", {{"id", 99}, {"note", "x"}}).contains("no review comment"));
        QVERIFY(client.call("resolve_review_comment", {{"id", read.value("id")}, {"note", "Renamed it"}}).contains("left: 0"));
        QCOMPARE(store->comments().first().note, QString("Renamed it"));
        QVERIFY(window.statusBar()->currentMessage().contains("Renamed it"));
        QVERIFY(!read.contains("written_by"));
        // Pull Request 上的意見是別人寫的，要讓代理知道 / Others wrote the comments of a pull request, and the agent is told so.
        comment.source = "https://github.com/o/r/pull/7#discussion_r1";
        store->addFromPullRequest({comment});
        const QJsonObject other = QJsonDocument::fromJson(client.call("get_review_comments").toUtf8()).array().first().toObject();
        QVERIFY(other.value("written_by").toString().contains("other people"));
    }

    void theProgressNoteIsKeptForTheOverview() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        writeFile(dir.filePath("main.py"), "x = 1\n");
        je::MainWindow window;
        window.startWith(QDir::cleanPath(dir.path()));
        Client client(dir.path());
        QVERIFY(client.call("report_progress", {{"note", "  "}}).contains("empty"));
        QCOMPARE(client.call("report_progress", {{"note", "Added rounding,\nnow testing"}}), QString("The user can see it."));
        QVERIFY(window.statusBar()->currentMessage().contains("Added rounding, now testing"));
        const je::CheckpointStore store = je::openCheckpointStore(je::checkpointContext(dir.path()), QDir(je::configDirectory()).filePath("checkpoints"), nullptr);
        QVERIFY(store.isValid());
        const std::optional<je::ProgressNote> note = je::readProgressNote(store);
        QVERIFY(note && note->text == "Added rounding, now testing" && !note->ready);
        QCOMPARE(client.call("report_progress", {{"note", "Rounding works"}, {"ready_for_review", true}}), QString("The user can see it."));
        QVERIFY(je::readProgressNote(store)->ready);
        // 沒有代理回報狀態時才通知，免得同一件事說兩次 / Announced only when no agent reports its state, so nothing is said twice.
        const auto& entries = je::NotificationCenter::of(&window)->log().entries();
        QVERIFY(std::any_of(entries.cbegin(), entries.cend(), [](const je::NotificationEntry& entry) { return entry.title == "Ready for review" && entry.content == "Rounding works"; }));
    }

    void theHelperEndsWithItsLastClient() {
        QTemporaryDir dir;
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.startWith(QDir::cleanPath(dir.path()));
        const auto helpers = [&window] {
            const auto processes = window.findChildren<QProcess*>();
            return std::count_if(processes.begin(), processes.end(), [](const QProcess* process) { return process->program().contains("JEditorMcp"); });
        };
        QCOMPARE(helpers(), 0);
        {
            Client client(dir.path());
            QVERIFY(client.call("get_open_files").contains("No files are open"));
            QCOMPARE(helpers(), 1);
        }
        QTRY_COMPARE(helpers(), 0);
    }

    // 啟動失敗時 QProcess 不發 finished；之後要能再試 / QProcess emits no finished when a start fails, and it must be possible to try again.
    void aHelperThatCannotStartIsReportedAndTriedAgain() {
        QTemporaryDir dir;
        const QString program = dir.filePath("helper.exe");
        writeFile(program, "not a program");
        QVERIFY(QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        je::McpBridge bridge(je::McpBridge::Tool(), nullptr, program);
        QSignalSpy failed(&bridge, &je::McpBridge::failed);
        bridge.join(je::newMcpPipeName());
        QTRY_COMPARE(failed.size(), 1);
        bridge.join(je::newMcpPipeName());
        QTRY_COMPARE(failed.size(), 2);
        QVERIFY(QFile::remove(program));
        QVERIFY(QFile::copy(QStringLiteral(JEDITOR_MCP_HELPER), program));
        bridge.startHttp(0);
        QTRY_VERIFY_WITH_TIMEOUT(bridge.servesHttp(), 10000);
        QCOMPARE(failed.size(), 2);
        QSignalSpy changed(&bridge, &je::McpBridge::stateChanged);
        auto* helper = bridge.findChild<QProcess*>();
        QVERIFY(helper != nullptr);
        QSignalSpy ended(helper, &QProcess::finished);
        bridge.stopHttp();
        QTRY_VERIFY_WITH_TIMEOUT(!ended.isEmpty() || bridge.findChild<QProcess*>() == nullptr, 10000);
    }

    // 最後一個用戶端剛離開時，輔助程式已經結束而視窗還不知道 / Just after the last client left, the helper has ended and the window does not know yet.
    void aClientThatComesWhileTheHelperEndsIsNotLost() {
        QLocalServer first;
        QVERIFY(first.listen(je::newMcpPipeName()));
        je::McpBridge bridge{je::McpBridge::Tool()};
        bridge.join(first.serverName());
        QTRY_VERIFY_WITH_TIMEOUT(first.hasPendingConnections(), 10000);
        std::unique_ptr<QLocalSocket> client(first.nextPendingConnection());
        QTRY_COMPARE(bridge.clients(), 1);
        client->abort();
        // 不處理事件，視窗才不會先收到結束的通知 / No events are handled, or the window would hear of the end first.
        QThread::msleep(1500);
        QLocalServer second;
        QVERIFY(second.listen(je::newMcpPipeName()));
        bridge.join(second.serverName());
        QTRY_VERIFY_WITH_TIMEOUT(second.hasPendingConnections(), 10000);
        std::unique_ptr<QLocalSocket> next(second.nextPendingConnection());
        QTRY_COMPARE(bridge.clients(), 1);
        next->abort();
        QThread::msleep(1500);
        bridge.startHttp(0);
        QTRY_VERIFY_WITH_TIMEOUT(bridge.servesHttp(), 10000);
        bridge.stopHttp();
    }

    // 前一次連線的期限（十秒）不能讓後一次提早失敗，所以這個測試要等它過去
    // The limit of an earlier attempt, ten seconds, must not end a later one early. The test has to wait until it is over.
    void anEarlierAttemptDoesNotEndTheNext() {
        QTemporaryDir dir;
        const QString root = QDir::cleanPath(dir.path());
        QFileSystemWatcher watcher;
        je::ProjectInstance window(QDir(je::configDirectory()).filePath("instances"), &watcher);
        window.claim(root);
        QVERIFY(window.isClaimed());
        QPointer<QLocalSocket> pipe;
        int delayMs = 0;
        connect(&window, &je::ProjectInstance::requested, &window, [&](const je::LaunchRequest& launch) {
            QTimer::singleShot(delayMs, &window, [&pipe, &window, name = launch.mcpPipe] {
                auto* socket = new QLocalSocket(&window);
                pipe = socket;
                connect(socket, &QLocalSocket::readyRead, socket, [socket] {
                    while (socket->canReadLine()) {
                        const QJsonObject call = QJsonDocument::fromJson(socket->readLine()).object();
                        const QJsonObject answer{{"call", call.value("call")}, {"result", je::mcpTextResult("answered")}};
                        socket->write(QJsonDocument(answer).toJson(QJsonDocument::Compact) + '\n');
                    }
                });
                connect(socket, &QLocalSocket::connected, socket, [socket] { socket->write("{\"access\":\"read\"}\n"); });
                socket->connectToServer(name);
            });
        });
        Client client(root);
        QElapsedTimer sinceFirst;
        sinceFirst.start();
        QCOMPARE(client.call("get_open_files"), QString("answered"));
        QVERIFY(pipe);
        delete pipe.data();
        constexpr int kSecondCallMs = 8500;
        QTest::qWait(static_cast<int>(std::max<qint64>(0, kSecondCallMs - sinceFirst.elapsed())));
        delayMs = 4000;
        QCOMPARE(client.call("get_open_files"), QString("answered"));
        delete pipe.data();
    }

    void aTakenPortIsReplaced() {
        QTcpServer taken;
        QVERIFY(taken.listen(QHostAddress::LocalHost, 0));
        QProcess helper;
        helper.start(QStringLiteral(JEDITOR_MCP_HELPER));
        QVERIFY(helper.waitForStarted());
        helper.write("{\"port\":" + QByteArray::number(taken.serverPort()) + ",\"token\":\"" + kToken + "\"}\n");
        QTRY_VERIFY(helper.canReadLine());
        const int port = QJsonDocument::fromJson(helper.readLine()).object().value("listening").toInt();
        QVERIFY(port > 0);
        QVERIFY(port != taken.serverPort());
        helper.write("{\"port\":-1}\n");
        QVERIFY(helper.waitForFinished(5000));
    }
};

QTEST_MAIN(TestMcp)
#include "test_mcp.moc"
