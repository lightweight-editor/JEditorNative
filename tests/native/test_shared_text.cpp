#include "core/SharedText.h"

#include <QRandomGenerator>
#include <QtTest>

namespace {

using je::TextOp;
using je::TextOps;

TextOp ins(int position, const QString& text) {
    return {TextOp::Kind::Insert, position, text, 0};
}

TextOp del(int position, int length) {
    return {TextOp::Kind::Delete, position, {}, length};
}

// 兩邊各自從同一份文字做操作，轉換後兩種套用順序要得到相同結果
// Both sides edit the same text; after transforming, both application orders must give the same result.
QString converge(const QString& start, const TextOps& a, const TextOps& b, bool aFirst) {
    const auto [aAfter, bAfter] = je::transformTextOps(a, b, aFirst);
    QString left = start;
    QString right = start;
    if (!je::applyTextOps(left, a) || !je::applyTextOps(left, bAfter) || !je::applyTextOps(right, b) || !je::applyTextOps(right, aAfter)) {
        return QStringLiteral("<invalid>");
    }
    return left == right ? left : QStringLiteral("<diverged %1 | %2>").arg(left, right);
}

struct Participant {
    int site;
    QString text;
    je::SharedClientDocument document;
    QList<je::SharedClientDocument::Outgoing> outbox;
    QList<std::tuple<int, int, TextOps>> inbox;
};

TextOps randomEdit(const QString& text, QRandomGenerator& random) {
    const int position = static_cast<int>(random.bounded(text.size() + 1));
    if (text.isEmpty() || random.bounded(2) == 0) {
        return {ins(position, QString(QChar(u'a' + random.bounded(26))).repeated(1 + random.bounded(3)))};
    }
    const int at = static_cast<int>(random.bounded(text.size()));
    return {del(at, 1 + static_cast<int>(random.bounded(std::min<qsizetype>(3, text.size() - at))))};
}

}  // namespace

class TestSharedText : public QObject {
    Q_OBJECT

private slots:
    void pairsConvergeWithoutLosingText() {
        QCOMPARE(converge("abc", {ins(1, "X")}, {ins(1, "Y")}, true), QString("aXYbc"));
        QCOMPARE(converge("abc", {ins(1, "X")}, {ins(1, "Y")}, false), QString("aYXbc"));
        QCOMPARE(converge("abcdef", {del(1, 4)}, {ins(3, "Z")}, true), QString("aZf"));
        QCOMPARE(converge("abcdef", {del(1, 3)}, {del(2, 3)}, true), QString("af"));
        QCOMPARE(converge("abcdef", {del(0, 2), ins(0, "XY")}, {del(1, 4), ins(1, "Q")}, false), QString("QXYf"));
        QCOMPARE(converge("abcdef", {del(0, 2), ins(0, "XY")}, {del(1, 4), ins(1, "Q")}, true), QString("XYQf"));
        QString text = "abc";
        QVERIFY(!je::applyTextOps(text, {ins(9, "x")}));
        QVERIFY(!je::applyTextOps(text, {del(1, 1), del(2, 5)}));
        QCOMPARE(text, QString("abc"));
        const TextOps ops{ins(2, "中文"), del(0, 1)};
        QCOMPARE(*je::textOpsFromJson(je::textOpsToJson(ops)), ops);
        QVERIFY(!je::textOpsFromJson(QJsonArray{QJsonObject{{"x", 1}}}));
        QVERIFY(!je::textOpsFromJson(QJsonArray{QJsonObject{{"d", 1}, {"n", -2}}}));
    }

    void invitationsRoundTrip() {
        const QByteArray secret(32, '\x5a');
        const QString text = je::shareInvitation({"192.168.1.20", 50123, secret});
        QCOMPARE(text, QString("jeshare:192.168.1.20:50123:") + QString("5a").repeated(32));
        const auto parsed = je::parseShareInvitation("  " + text + "\n");
        QVERIFY(parsed);
        QCOMPARE(parsed->host, QString("192.168.1.20"));
        QCOMPARE(parsed->port, quint16(50123));
        QCOMPARE(parsed->secret, secret);
        const auto ipv6 = je::parseShareInvitation(je::shareInvitation({"fe80::1", 7, secret}));
        QVERIFY(ipv6 && ipv6->host == "fe80::1" && ipv6->port == 7);
        QVERIFY(!je::parseShareInvitation("jeshare:host:0:" + QString(64, u'a')));
        QVERIFY(!je::parseShareInvitation("jeshare:host:70000:" + QString(64, u'a')));
        QVERIFY(!je::parseShareInvitation("jeshare:host:80:" + QString(63, u'a')));
        QVERIFY(!je::parseShareInvitation("jeshare:host:80:" + QString(64, u'g')));
        QVERIFY(!je::parseShareInvitation("jeshare:bad host:80:" + QString(64, u'a')));
        QVERIFY(!je::parseShareInvitation("http:host:80:" + QString(64, u'a')));
    }

    void randomConcurrentEditingConverges() {
        QRandomGenerator random(20261218);
        for (int round = 0; round < 2000; ++round) {
            const QString start = "shared text";
            je::SharedHostDocument host(start);
            QList<Participant> people;
            for (int site = 1; site <= 3; ++site) {
                people.append({site, start, je::SharedClientDocument(site, 0), {}, {}});
            }
            for (int step = 0; step < 60; ++step) {
                Participant& person = people[random.bounded(static_cast<int>(people.size()))];
                const int action = static_cast<int>(random.bounded(3));
                if (action == 0) {
                    const TextOps edit = randomEdit(person.text, random);
                    QVERIFY(je::applyTextOps(person.text, edit));
                    if (auto out = person.document.localEdit(edit)) {
                        person.outbox.append(*out);
                    }
                } else if (action == 1 && !person.outbox.isEmpty()) {
                    const auto out = person.outbox.takeFirst();
                    const auto applied = host.receive(person.site, out.base, out.ops);
                    QVERIFY(applied);
                    for (Participant& other : people) {
                        other.inbox.append({person.site, host.revision(), *applied});
                    }
                } else if (!person.inbox.isEmpty()) {
                    const auto [site, revision, ops] = person.inbox.takeFirst();
                    const auto incoming = person.document.serverOps(site, revision, ops);
                    QVERIFY(je::applyTextOps(person.text, incoming.apply));
                    if (incoming.send) {
                        person.outbox.append(*incoming.send);
                    }
                }
            }
            // 把所有訊息送完 / Deliver everything still in flight.
            for (bool busy = true; busy;) {
                busy = false;
                for (Participant& person : people) {
                    while (!person.outbox.isEmpty()) {
                        busy = true;
                        const auto out = person.outbox.takeFirst();
                        const auto applied = host.receive(person.site, out.base, out.ops);
                        QVERIFY(applied);
                        for (Participant& other : people) {
                            other.inbox.append({person.site, host.revision(), *applied});
                        }
                    }
                    while (!person.inbox.isEmpty()) {
                        busy = true;
                        const auto [site, revision, ops] = person.inbox.takeFirst();
                        const auto incoming = person.document.serverOps(site, revision, ops);
                        QVERIFY(je::applyTextOps(person.text, incoming.apply));
                        if (incoming.send) {
                            person.outbox.append(*incoming.send);
                        }
                    }
                }
            }
            for (const Participant& person : people) {
                QVERIFY2(person.text == host.text(), qPrintable(QStringLiteral("round %1 site %2: %3 vs %4")
                                                                    .arg(round).arg(person.site).arg(person.text, host.text())));
                QVERIFY(person.document.idle());
            }
        }
    }
};

QTEST_GUILESS_MAIN(TestSharedText)
#include "test_shared_text.moc"
