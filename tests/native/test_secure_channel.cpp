#include "core/SecureChannel.h"

#include <QtTest>

class TestSecureChannel : public QObject {
    Q_OBJECT

private slots:
    void aesGcmMatchesKnownAnswers() {
        const QByteArray key(32, '\0');
        const QByteArray nonce(12, '\0');
        QCOMPARE(je::sealAesGcm(key, nonce, {})->toHex(), QByteArray("530f8afbc74536b9a963b4f1c4cb738b"));
        const auto sealed = je::sealAesGcm(key, nonce, QByteArray(16, '\0'));
        QCOMPARE(sealed->toHex(), QByteArray("cea7403d4d606b6e074ec5d3baf39d18d0d1c8a799996bf0265b98b5d48ab919"));
        QCOMPARE(*je::openAesGcm(key, nonce, *sealed), QByteArray(16, '\0'));
        QByteArray tampered = *sealed;
        tampered[3] = static_cast<char>(tampered[3] ^ 1);
        QVERIFY(!je::openAesGcm(key, nonce, tampered));
        QVERIFY(!je::sealAesGcm(QByteArray(16, '\0'), nonce, "x"));
    }

    void channelsRoundTripAndRejectForgeries() {
        const QByteArray secret(32, 's');
        const QByteArray guestSalt(16, 'g');
        const QByteArray hostSalt(16, 'h');
        je::SecureChannel host(secret, guestSalt, hostSalt, true);
        je::SecureChannel guest(secret, guestSalt, hostSalt, false);
        // 分開呼叫：運算元的求值順序未定，計數器才不會顛倒 / Separate calls, since operand order is unspecified and would swap the counters.
        QByteArray wire = *guest.seal("hello 中文");
        wire += *guest.seal("second");
        QByteArray partial = wire.left(7);
        QVERIFY(!host.open(partial).ready);
        auto first = host.open(wire);
        QVERIFY(first.ready);
        QCOMPARE(QString::fromUtf8(first.plaintext), QString("hello 中文"));
        QCOMPARE(host.open(wire).plaintext, QByteArray("second"));
        QByteArray reply = *host.seal("ok");
        QCOMPARE(guest.open(reply).plaintext, QByteArray("ok"));
        // 重放：同一個訊框第二次就對不上計數器 / A replay: the same frame no longer matches the counter.
        QByteArray third = *guest.seal("third");
        QByteArray copy = third;
        QVERIFY(host.open(third).ready);
        QVERIFY(host.open(copy).failed);
        // 錯誤密鑰：連線失敗後應中斷，所以用新的通道檢查 / A wrong secret, checked on a fresh channel since a failure ends a connection.
        je::SecureChannel fresh(secret, guestSalt, hostSalt, true);
        je::SecureChannel intruder(QByteArray(32, 'x'), guestSalt, hostSalt, false);
        QByteArray forged = *intruder.seal("let me in");
        QVERIFY(fresh.open(forged).failed);
        QByteArray oversized("\x7f\xff\xff\xff", 4);
        QVERIFY(host.open(oversized).failed);
        bool invalid = false;
        QByteArray hello = je::secureHello(guestSalt);
        QCOMPARE(*je::takeSecureHello(hello, &invalid), guestSalt);
        QByteArray wrong("HTTP/1.1 200");
        QVERIFY(!je::takeSecureHello(wrong, &invalid) && invalid);
    }
};

QTEST_GUILESS_MAIN(TestSecureChannel)
#include "test_secure_channel.moc"
