#include "core/DapClient.h"
#include "core/JsonRpcFraming.h"
#include "core/LspClient.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QtTest>

#include <algorithm>
#include <cstdio>
#include <memory>

#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

namespace {

constexpr int kPastStopTimeoutMs = 2300;
constexpr int kOwnerTimeoutMs = 10000;
constexpr int kErrorTailBytes = 16 * 1024;

QStringList peer(const QString& mode) {
    return {QCoreApplication::applicationFilePath(), "--rpc-peer", mode};
}

void reply(const QJsonObject& message) {
    const QByteArray bytes = je::MessageFramer::encode(message);
    std::fwrite(bytes.constData(), 1, static_cast<size_t>(bytes.size()), stdout);
    std::fflush(stdout);
}

bool touch(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly);
}

void confirmRelease() {
    constexpr int kAttempts = 200;
    constexpr int kIntervalMs = 10;
    for (int i = 0; i < kAttempts && !QFile::exists("released"); ++i) {
        QThread::msleep(kIntervalMs);
    }
    if (QFile::exists("released")) {
        // Windows 還在使用工作目錄時，測試端無法移除暫存資料夾。
        // Leave the temporary working directory before the parent removes it on Windows.
        const QString confirmed = QDir::current().filePath("confirmed");
        QDir::setCurrent(QCoreApplication::applicationDirPath());
        touch(confirmed);
    }
}

void floodAdapter(const QJsonObject& request) {
    const auto output = [](const QString& text, const QString& category) {
        reply({{"type", "event"}, {"event", "output"},
               {"body", QJsonObject{{"output", text}, {"category", category}}}});
    };
    for (int i = 0; i < 5000; ++i) {
        output("noise\n", "stdout");
    }
    reply({{"type", "event"}, {"event", "stopped"}, {"body", QJsonObject{{"threadId", 7}}}});
    output(QStringLiteral("a🟦").repeated(400000) + "first-tail\n", "stdout");
    reply({{"type", "response"}, {"request_seq", request["seq"]}, {"success", true}});
    output(QStringLiteral("x\n").repeated(2000) + "final-tail", "stderr");
    touch("sent");
}

// 測試程式自己扮演伺服器，沒有 Python 或語言伺服器也能驗證真正的管道。
// The test doubles as the child process to exercise real pipes without Python or an installed server.
int runPeer(const QString& mode) {
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    je::MessageFramer framer;
    for (int byte = std::getc(stdin); byte != EOF; byte = std::getc(stdin)) {
        framer.append(QByteArray(1, static_cast<char>(byte)));
        const auto body = framer.next();
        if (!body) {
            continue;
        }
        const QJsonObject request = QJsonDocument::fromJson(*body).object();
        if (mode == "flood") {
            floodAdapter(request);
            return 0;
        }
        if (mode == "adapter") {
            std::fputs("Content-Length: 1\r\n\r\n?", stdout);
            reply({{"type", "response"}, {"request_seq", request["seq"]}, {"success", true},
                   {"body", request["arguments"]}});
            std::fputs(QByteArray(kErrorTailBytes * 2, 'x').constData(), stderr);
            std::fputs("last error", stderr);
            return 0;
        }
        const QString method = request["method"].toString();
        if (method == "initialize" && mode == "folders") {
            const QJsonObject support{{"supported", true}, {"changeNotifications", "session-folders"}};
            const QJsonObject workspace{{"workspaceFolders", support}};
            const QJsonObject capabilities{{"workspace", workspace}};
            reply({{"jsonrpc", "2.0"}, {"id", request["id"]}, {"result", QJsonObject{{"capabilities", capabilities}}}});
            continue;
        }
        if (method == "initialize" && mode == "broken-pipe") {
            std::fclose(stdin);
            reply({{"jsonrpc", "2.0"}, {"id", request["id"]}, {"result", QJsonObject{}}});
            QThread::msleep(kOwnerTimeoutMs);
            return 1;
        }
        if (method == "exit") {
            break;
        }
        if (method == "shutdown" && mode == "hang") {
            QThread::msleep(kOwnerTimeoutMs);
            return 1;
        }
        if (method == "shutdown" && mode == "handshake") {
            confirmRelease();
        }
        if (method == "cancelled") {
            return 1;
        }
        if (request.contains("id")) {
            reply({{"jsonrpc", "2.0"}, {"id", request["id"]}, {"result", request["params"]}});
        }
    }
    return 0;
}

// 在用戶端和兩個子程序都還存活時銷毀應用程式，驗證最後一次回收。
// Destroy the application with both clients and children alive to exercise final thread cleanup.
int runOwner(QCoreApplication& app) {
    auto* server = new je::LspClient(&app);
    auto* adapter = new je::DapClient(&app);
    QObject::connect(server, &je::LspClient::ready, &app, [] { QCoreApplication::exit(0); });
    QTimer::singleShot(kOwnerTimeoutMs, &app, [] { QCoreApplication::exit(2); });
    if (!adapter->start(peer("server"), QDir::currentPath(), QProcessEnvironment::systemEnvironment())
        || !server->start(peer("server"), QDir::currentPath())) {
        return 1;
    }
    return app.exec();
}

}  // namespace

class TestRpcProcess : public QObject {
    Q_OBJECT

private slots:
    void workspaceFoldersUseRegistrationAndReportOnlyTheDelta();
    void concurrentPeersDeliverOnClientThread();
    void adapterFloodKeepsControlMessagesAndTheLastOutputBeforeExit();
    void startupFailureCompletesPendingRequestOnce();
    void failedServerDoesNotReplayRequestsOnRestart();
    void brokenPipeFailsPendingRequest();
    void destroyingClientDoesNotWaitForPeer();
    void stoppingDuringStartupCancelsQueuedRequests();
    void unresponsiveServerDoesNotDelayAdapter();
    void staleTimeoutCannotKillNextServer();
    void applicationExitReapsActiveChildren();
};

void TestRpcProcess::adapterFloodKeepsControlMessagesAndTheLastOutputBeforeExit() {
    QTemporaryDir dir;
    je::DapClient adapter;
    QSignalSpy exited(&adapter, &je::DapClient::exited);
    QStringList events;
    qsizetype characters = 0;
    qsizetype largestChunk = 0;
    qsizetype mostLines = 0;
    bool validUtf16 = true;
    bool yielded = false;
    connect(&adapter, &je::DapClient::event, this, [&](const QString& name, const QJsonObject& body) {
        if (name == "stopped") {
            events << QString::number(body["threadId"].toInt());
        }
        if (name != "output") {
            return;
        }
        const auto text = body["output"].toString();
        if (!characters) {
            QTimer::singleShot(0, &adapter, [&] { yielded = true; });
        }
        if (text.endsWith("final-tail")) {
            QVERIFY(yielded);
        }
        characters += text.size();
        largestChunk = std::max(largestChunk, text.size());
        mostLines = std::max(mostLines, text.count(u'\n'));
        validUtf16 &= text == QString::fromUtf8(text.toUtf8());
        if (text.endsWith("first-tail\n") || text.endsWith("final-tail")) {
            events << body["category"].toString();
        }
    });
    connect(&adapter, &je::DapClient::exited, this, [&] { events << "exit"; });
    QVERIFY(adapter.start(peer("flood"), dir.path(), QProcessEnvironment::systemEnvironment()));
    adapter.request("threads", {}, this, [&](bool ok, const QJsonObject&, const QString&) {
        events << (ok ? "reply" : "failure");
    });
    // 暫時不處理用戶端事件，驗證輸出在進入 GUI 佇列之前就有上限。
    // Stall the consumer so the test exercises the limit before events reach the GUI.
    QElapsedTimer wait;
    wait.start();
    while (!QFile::exists(dir.filePath("sent")) && wait.elapsed() < kOwnerTimeoutMs) {
        QThread::msleep(5);
    }
    QVERIFY(QFile::exists(dir.filePath("sent")));
    QTRY_COMPARE_WITH_TIMEOUT(exited.size(), 1, kOwnerTimeoutMs);
    QCOMPARE(events, QStringList({"7", "stdout", "reply", "stderr", "exit"}));
    QVERIFY(validUtf16);
    QVERIFY2(characters <= 300 * 1024, qPrintable(QString::number(characters)));
    QVERIFY(largestChunk <= 4096);
    QVERIFY(mostLines <= 128);
}

void TestRpcProcess::workspaceFoldersUseRegistrationAndReportOnlyTheDelta() {
    QTemporaryDir dir;
    je::LspClient server;
    QSignalSpy sent(&server, &je::LspClient::messageSent);
    QSignalSpy stopped(&server, &je::LspClient::stopped);
    const auto a = dir.filePath("first");
    const auto b = dir.filePath("second");
    const auto c = dir.filePath("new folder");
    QVERIFY(server.start(peer("folders"), dir.path(), {dir.path(), a, b}));
    const auto params = sent.first().first().toJsonObject().value("params").toObject();
    const auto initial = params.value("workspaceFolders").toArray();
    QCOMPARE(initial.size(), 3);
    QCOMPARE(initial.first().toObject().value("uri").toString(), je::pathToUri(dir.path()));
    QCOMPARE(initial.last().toObject().value("name").toString(), QString("second"));
    QTRY_VERIFY(server.isReady());
    sent.clear();
    QVERIFY(server.setWorkspaceFolders({dir.path(), b, c}));
    QCOMPARE(sent.size(), 1);
    const auto message = sent.takeLast().first().toJsonObject();
    QCOMPARE(message.value("method").toString(), QString("workspace/didChangeWorkspaceFolders"));
    const auto change = message.value("params").toObject().value("event").toObject();
    QCOMPARE(change.value("added").toArray().size(), 1);
    QCOMPARE(change.value("added").toArray().first().toObject().value("uri").toString(), je::pathToUri(c));
    QCOMPARE(change.value("removed").toArray(), QJsonArray{initial.at(1)});
    QVERIFY(server.setWorkspaceFolders({dir.path(), b, c}));
    QVERIFY(sent.isEmpty());
    server.processMessage({{"jsonrpc", "2.0"}, {"id", 51}, {"method", "workspace/workspaceFolders"}});
    const auto folders = sent.takeLast().first().toJsonObject().value("result").toArray();
    QCOMPARE(folders.size(), 3);
    QCOMPARE(folders.last().toObject().value("name").toString(), QString("new folder"));
    const QJsonObject registration{{"method", "workspace/didChangeWorkspaceFolders"}, {"id", "session-folders"}};
    server.processMessage({{"jsonrpc", "2.0"}, {"id", 52}, {"method", "client/unregisterCapability"},
                           {"params", QJsonObject{{"unregisterations", QJsonArray{registration}}}}});
    QVERIFY(!server.setWorkspaceFolders({dir.path(), a}));
    server.processMessage({{"jsonrpc", "2.0"}, {"id", 53}, {"method", "client/registerCapability"},
                           {"params", QJsonObject{{"registrations", QJsonArray{registration}}}}});
    QVERIFY(server.setWorkspaceFolders({dir.path(), a}));
    server.stop();
    QTRY_VERIFY(!stopped.isEmpty());
}

void TestRpcProcess::concurrentPeersDeliverOnClientThread() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    je::LspClient server;
    je::DapClient adapter;
    QSignalSpy exited(&adapter, &je::DapClient::exited);
    QSignalSpy log(&adapter, &je::DapClient::logMessage);
    QSignalSpy stopped(&server, &je::LspClient::stopped);
    QVERIFY(server.start(peer("server"), dir.path()));
    QVERIFY(adapter.start(peer("adapter"), dir.path(), QProcessEnvironment::systemEnvironment()));
    const QJsonObject params{{"text", "測試"}};
    int responses = 0;
    const int cancelled = server.request("cancelled", {}, this, [](auto, auto) { QFAIL("Cancelled handler"); });
    server.cancelRequest(cancelled);
    {
        QObject context;
        server.request("expired", {}, &context, [](auto, auto) { QFAIL("Expired handler"); });
    }
    server.request("echo", params, this, [&](const QJsonValue& value, const QJsonObject& error) {
        QCOMPARE(QThread::currentThread(), thread());
        QVERIFY(error.isEmpty());
        QCOMPARE(value.toObject(), params);
        ++responses;
    });
    adapter.request("echo", params, this, [&](bool success, const QJsonObject& body, const QString&) {
        QCOMPARE(QThread::currentThread(), thread());
        QVERIFY(success);
        QCOMPARE(body, params);
        ++responses;
    });
    QTRY_COMPARE(exited.count(), 1);
    QCOMPARE(log.count(), 1);
    QCOMPARE(adapter.errorOutput().size(), kErrorTailBytes);
    QVERIFY(adapter.errorOutput().endsWith("last error"));
    QTRY_COMPARE(responses, 2);
    server.stop();
    QTRY_COMPARE(stopped.count(), 1);
    QCOMPARE(stopped.first().first().toBool(), false);
}

void TestRpcProcess::startupFailureCompletesPendingRequestOnce() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    je::DapClient adapter;
    QSignalSpy exited(&adapter, &je::DapClient::exited);
    QSignalSpy log(&adapter, &je::DapClient::logMessage);
    QVERIFY(adapter.start({"jeditor-missing-rpc-executable"}, dir.path(), QProcessEnvironment::systemEnvironment()));
    int failures = 0;
    adapter.request("initialize", {}, this, [&](bool success, const QJsonObject&, const QString&) {
        QVERIFY(!success);
        ++failures;
    });
    QTRY_COMPARE(exited.count(), 1);
    QCOMPARE(log.count(), 1);
    QCOMPARE(failures, 1);
    QVERIFY(!adapter.isRunning());
    QVERIFY(adapter.start(peer("adapter"), dir.path(), QProcessEnvironment::systemEnvironment()));
    adapter.request("next", {}, this, {});
    QTRY_COMPARE(exited.count(), 2);
    QCOMPARE(failures, 1);
}

void TestRpcProcess::failedServerDoesNotReplayRequestsOnRestart() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    je::LspClient server;
    QSignalSpy stopped(&server, &je::LspClient::stopped);
    QSignalSpy log(&server, &je::LspClient::logMessage);
    QVERIFY(server.start({"jeditor-missing-rpc-executable"}, dir.path()));
    int errors = 0;
    server.request("cancelled", {}, this, [&](const QJsonValue&, const QJsonObject& error) {
        QVERIFY(!error.isEmpty());
        ++errors;
    });
    QTRY_COMPARE(stopped.count(), 1);
    QCOMPARE(stopped.first().first().toBool(), true);
    QCOMPARE(log.count(), 1);
    QCOMPARE(errors, 1);
    QVERIFY(server.start(peer("server"), dir.path()));
    bool acknowledged = false;
    server.request("echo", {}, this, [&](const QJsonValue&, const QJsonObject& error) {
        acknowledged = error.isEmpty();
    });
    QTRY_VERIFY(acknowledged);
    server.stop();
    QTRY_COMPARE(stopped.count(), 2);
    QCOMPARE(stopped.last().first().toBool(), false);
    QCOMPARE(errors, 1);
}

void TestRpcProcess::brokenPipeFailsPendingRequest() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    je::LspClient server;
    QSignalSpy stopped(&server, &je::LspClient::stopped);
    QSignalSpy log(&server, &je::LspClient::logMessage);
    QVERIFY(server.start(peer("broken-pipe"), dir.path()));
    int errors = 0;
    server.request("echo", {}, this, [&](const QJsonValue&, const QJsonObject& error) {
        QVERIFY(!error.isEmpty());
        ++errors;
    });
    QTRY_COMPARE(stopped.count(), 1);
    QVERIFY(!log.isEmpty());
    QCOMPARE(stopped.first().first().toBool(), true);
    QCOMPARE(errors, 1);
}

void TestRpcProcess::destroyingClientDoesNotWaitForPeer() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    auto server = std::make_unique<je::LspClient>();
    QVERIFY(server->start(peer("handshake"), dir.path()));
    QTRY_VERIFY(server->isReady());
    // 如果解構子等子程序結束，它會先逾時殺掉正在等我們的子程序。
    // A blocking destructor would time out and kill the peer before the caller can let it exit.
    server.reset();
    QVERIFY(touch(dir.filePath("released")));
    QTRY_VERIFY(QFile::exists(dir.filePath("confirmed")));
}

void TestRpcProcess::stoppingDuringStartupCancelsQueuedRequests() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    je::LspClient server;
    QSignalSpy ready(&server, &je::LspClient::ready);
    QSignalSpy stopped(&server, &je::LspClient::stopped);
    QVERIFY(server.start(peer("server"), dir.path()));
    int errors = 0;
    server.request("echo", {}, this, [&](const QJsonValue&, const QJsonObject& error) {
        QVERIFY(!error.isEmpty());
        ++errors;
    });
    server.stop();
    QTRY_COMPARE(stopped.count(), 1);
    QCOMPARE(stopped.first().first().toBool(), false);
    QCOMPARE(ready.count(), 0);
    QCOMPARE(errors, 1);
    QVERIFY(!server.isRunning());
}

void TestRpcProcess::unresponsiveServerDoesNotDelayAdapter() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    je::LspClient server;
    je::DapClient adapter;
    QSignalSpy stopped(&server, &je::LspClient::stopped);
    QSignalSpy exited(&adapter, &je::DapClient::exited);
    QVERIFY(adapter.start(peer("adapter"), dir.path(), QProcessEnvironment::systemEnvironment()));
    QVERIFY(server.start(peer("hang"), dir.path()));
    QTRY_VERIFY(server.isReady());
    server.stop();
    adapter.request("echo", {}, this, {});
    QTRY_COMPARE(exited.count(), 1);
    QCOMPARE(stopped.count(), 0);
    QTRY_COMPARE(stopped.count(), 1);
    QVERIFY(!server.isRunning());
}

void TestRpcProcess::staleTimeoutCannotKillNextServer() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    je::LspClient server;
    QSignalSpy stopped(&server, &je::LspClient::stopped);
    QVERIFY(server.start(peer("server"), dir.path()));
    QTRY_VERIFY(server.isReady());
    server.stop();
    QTRY_COMPARE(stopped.count(), 1);
    QVERIFY(server.start(peer("server"), dir.path()));
    QTRY_VERIFY(server.isReady());
    QTest::qWait(kPastStopTimeoutMs);
    QVERIFY(server.isReady());
    server.stop();
    QTRY_COMPARE(stopped.count(), 2);
    QCOMPARE(stopped.last().first().toBool(), false);
}

void TestRpcProcess::applicationExitReapsActiveChildren() {
    QProcess owner;
    QSignalSpy finished(&owner, &QProcess::finished);
    owner.start(QCoreApplication::applicationFilePath(), {"--rpc-owner"});
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, kOwnerTimeoutMs);
    const QByteArray errors = owner.readAllStandardError();
    QVERIFY2(errors.isEmpty(), errors.constData());
    QCOMPARE(owner.exitStatus(), QProcess::NormalExit);
    QCOMPARE(owner.exitCode(), 0);
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().value(1) == "--rpc-peer") {
        return runPeer(app.arguments().value(2));
    }
    if (app.arguments().value(1) == "--rpc-owner") {
        return runOwner(app);
    }
    TestRpcProcess test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_rpc_process.moc"
