#include "core/JsonRpcFraming.h"

#include <QJsonDocument>
#include <QtTest>

class TestJsonRpcFraming : public QObject {
    Q_OBJECT

private slots:
    void anEncodedMessageDecodesBackToTheSameObject() {
        const QJsonObject message{{"jsonrpc", "2.0"}, {"id", 7}, {"method", "initialize"}};
        je::MessageFramer framer;
        framer.append(je::MessageFramer::encode(message));
        const std::optional<QByteArray> body = framer.next();
        QVERIFY(body.has_value());
        QCOMPARE(QJsonDocument::fromJson(*body).object(), message);
        QVERIFY(!framer.next().has_value());
    }

    void aMessageSplitAcrossReadsWaitsForTheRest() {
        const QByteArray framed = je::MessageFramer::encode({{"id", 1}});
        je::MessageFramer framer;
        framer.append(framed.left(10));
        QVERIFY(!framer.next().has_value());
        framer.append(framed.mid(10, 5));
        QVERIFY(!framer.next().has_value());
        framer.append(framed.mid(15));
        QVERIFY(framer.next().has_value());
        QCOMPARE(framer.pendingBytes(), 0);
    }

    void twoMessagesInOneReadComeOutInOrder() {
        je::MessageFramer framer;
        framer.append(je::MessageFramer::encode({{"id", 1}}) + je::MessageFramer::encode({{"id", 2}}));
        QCOMPARE(QJsonDocument::fromJson(*framer.next()).object().value("id").toInt(), 1);
        QCOMPARE(QJsonDocument::fromJson(*framer.next()).object().value("id").toInt(), 2);
    }

    void headerNamesAreCaseInsensitiveAndOtherHeadersAreIgnored() {
        je::MessageFramer framer;
        framer.append("content-type: application/vscode-jsonrpc\r\nCONTENT-LENGTH: 2\r\n\r\n{}");
        QCOMPARE(framer.next().value(), QByteArray("{}"));
    }

    void aHeaderWithoutALengthIsDroppedAndTheNextMessageStillArrives() {
        je::MessageFramer framer;
        framer.append("X-Junk: 1\r\n\r\n");
        framer.append(je::MessageFramer::encode({{"id", 3}}));
        const std::optional<QByteArray> body = framer.next();
        QVERIFY(body.has_value());
        QCOMPARE(framer.malformedCount(), 1);
    }

    void anAbsurdLengthIsRejected() {
        je::MessageFramer framer;
        framer.append("Content-Length: 99999999999\r\n\r\n");
        QVERIFY(!framer.next().has_value());
        QCOMPARE(framer.malformedCount(), 1);
    }
};

QTEST_APPLESS_MAIN(TestJsonRpcFraming)
#include "test_json_rpc_framing.moc"
