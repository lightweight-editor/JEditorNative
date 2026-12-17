// DAP 用戶端：以錄好的訊息測試編號、回應配對、事件與反向請求，不需要真正的轉接器。
// The DAP client against recorded messages: numbering, response matching, events and reverse
// requests, with no real adapter.
#include "core/DapClient.h"
#include "core/JsonRpcFraming.h"

#include <QSignalSpy>
#include <QtTest>

#include <memory>

class TestDapClient : public QObject {
    Q_OBJECT

private:
    static QByteArray framed(const QJsonObject& message) { return je::MessageFramer::encode(message); }

private slots:
    void requestsAreNumberedAndAnswered() {
        je::DapClient client;
        QSignalSpy sent(&client, &je::DapClient::messageSent);
        bool success = false;
        QString threadName;
        const int seq = client.request("threads", {}, this, [&](bool ok, const QJsonObject& body, const QString&) {
            success = ok;
            threadName = body.value("threads").toArray().at(0).toObject().value("name").toString();
        });
        QCOMPARE(sent.size(), 1);
        const QJsonObject message = sent.at(0).at(0).toJsonObject();
        QCOMPARE(message.value("seq").toInt(), seq);
        QCOMPARE(message.value("type").toString(), QString("request"));
        QCOMPARE(message.value("command").toString(), QString("threads"));
        QVERIFY(!message.contains("arguments"));

        const QJsonObject body{{"threads", QJsonArray{QJsonObject{{"id", 1}, {"name", "MainThread"}}}}};
        client.receive(framed({{"seq", 7}, {"type", "response"}, {"request_seq", seq}, {"success", true}, {"command", "threads"}, {"body", body}}));
        QVERIFY(success);
        QCOMPARE(threadName, QString("MainThread"));
    }

    void failureCarriesTheMessage() {
        je::DapClient client;
        QString reason;
        const int seq = client.request("evaluate", {{"expression", "x"}}, this,
                                       [&](bool ok, const QJsonObject&, const QString& message) { reason = ok ? QString() : message; });
        client.receive(framed({{"seq", 2}, {"type", "response"}, {"request_seq", seq}, {"success", false}, {"message", "name 'x' is not defined"}}));
        QCOMPARE(reason, QString("name 'x' is not defined"));
    }

    void handlerIsDroppedWhenContextDies() {
        je::DapClient client;
        auto context = std::make_unique<QObject>();
        bool called = false;
        const int seq = client.request("threads", {}, context.get(), [&](bool, const QJsonObject&, const QString&) { called = true; });
        context.reset();
        client.receive(framed({{"seq", 3}, {"type", "response"}, {"request_seq", seq}, {"success", true}}));
        QVERIFY(!called);
    }

    void eventsAreSignalled() {
        je::DapClient client;
        QSignalSpy events(&client, &je::DapClient::event);
        // 兩則訊息黏在同一次讀取裡，第二則被切成兩半
        // Two messages in one read, the second split in half.
        const QByteArray first = framed({{"seq", 1}, {"type", "event"}, {"event", "initialized"}});
        const QByteArray second = framed({{"seq", 2}, {"type", "event"}, {"event", "stopped"},
                                          {"body", QJsonObject{{"reason", "breakpoint"}, {"threadId", 4}}}});
        client.receive(first + second.left(10));
        QCOMPARE(events.size(), 1);
        client.receive(second.mid(10));
        QCOMPARE(events.size(), 2);
        QCOMPARE(events.at(0).at(0).toString(), QString("initialized"));
        QCOMPARE(events.at(1).at(0).toString(), QString("stopped"));
        QCOMPARE(events.at(1).at(1).toJsonObject().value("threadId").toInt(), 4);
    }

    void reverseRequestsAreRefused() {
        je::DapClient client;
        QSignalSpy sent(&client, &je::DapClient::messageSent);
        client.receive(framed({{"seq", 9}, {"type", "request"}, {"command", "runInTerminal"}, {"arguments", QJsonObject{}}}));
        QCOMPARE(sent.size(), 1);
        const QJsonObject reply = sent.at(0).at(0).toJsonObject();
        QCOMPARE(reply.value("type").toString(), QString("response"));
        QCOMPARE(reply.value("request_seq").toInt(), 9);
        QCOMPARE(reply.value("command").toString(), QString("runInTerminal"));
        QCOMPARE(reply.value("success").toBool(), false);
    }
};

QTEST_GUILESS_MAIN(TestDapClient)
#include "test_dap_client.moc"
