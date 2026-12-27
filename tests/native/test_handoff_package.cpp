#include "core/HandoffAnchors.h"
#include "core/HandoffPackage.h"
#include "GitFixture.h"

#include <QtTest>

using namespace je;

class TestHandoffPackage : public QObject {
    Q_OBJECT

    static HandoffPackage sample() {
        HandoffPackage package;
        package.id = "one";
        package.items = {{.id = "1", .kind = PackageItem::Scope, .path = "!src/"},
                         {.id = "2", .kind = PackageItem::Comment, .path = "src/a.py", .line = 2, .lines = 1},
                         {.id = "3", .kind = PackageItem::Test, .node = "tests/test_a.py::test_cap[120]"},
                         {.id = "4", .kind = PackageItem::Criterion, .text = "上限 100", .link = "2"}};
        return package;
    }

private slots:
    void versionsAndPrivacy() {
        auto package = sample();
        const auto original = package;
        PackageObservation observation{"passed", QDateTime::currentDateTimeUtc(), QString(40, u'a')};
        package.items[2].observation = observation;
        const auto first = encodePackage(package);
        QVERIFY(!first.contains("passed"));
        const auto plain = decodePackage(first);
        QVERIFY2(plain.package, qPrintable(plain.error));
        QVERIFY(*plain.package == original);
        package.version = 2;
        const auto second = encodePackage(package);
        const auto read = decodePackage(second);
        QVERIFY2(read.package, qPrintable(read.error));
        QVERIFY(*read.package == package);
        QVERIFY(!decodePackage(QByteArray(second).replace("handoff/2", "handoff/1")).package);
        QVERIFY(!decodePackage(QByteArray(second).replace("passed", "accepted")).package);
        QVERIFY(!decodePackage(QByteArray(second).replace("handoff/2", "handoff/3")).package);
        package.items[3].text = "edit";
        QCOMPARE(original.items[3].text, QStringLiteral("上限 100"));
    }

    void rejectsBadFields() {
        const auto bytes = encodePackage(sample());
        QVERIFY(!decodePackage("{").package);
        QVERIFY(!decodePackage(QByteArray(bytes).replace("src/a.py", "a\\u001b.py")).package);
        QVERIFY(!decodePackage(QByteArray(bytes).replace("src/a.py", "a\\u202e.py")).package);
        QVERIFY(!decodePackage(QByteArray(bytes).replace("src/a.py", "x\xff")).package);
        for (const auto& field : {"command", "handled", "accepted", "code", "output", "environment", "source", "id"}) {
            const auto data = QByteArray(bytes).replace("\"kind\"", QByteArray("\"") + field + "\":\"bad\",\"kind\"");
            const auto result = decodePackage(data);
            QVERIFY(!result.package);
            QVERIFY(!result.error.isEmpty());
        }
        for (const auto& path : {"../a.py", "a/../b", ".. /x", "/tmp/a", "C:/x", "a:b", "\\\\host\\x", "aux.txt", ".git/index"}) {
            auto package = sample();
            package.items[1].path = path;
            QVERIFY(!decodePackage(encodePackage(package)).package);
        }
        auto package = sample();
        package.items[0].id = "3";
        QVERIFY(!decodePackage(encodePackage(package)).package);
        package = sample();
        package.items[3].link = "99";
        QVERIFY(!decodePackage(encodePackage(package)).package);
        package = sample();
        package.items[2].node = "-o::bad";
        QVERIFY(!decodePackage(encodePackage(package)).package);
    }

    void limitsAndAtomicWrite() {
        auto package = sample();
        for (int i = 5; i <= 100; ++i) {
            package.items.append({.id = QString::number(i), .kind = PackageItem::Scope, .path = "src/"});
        }
        auto bytes = encodePackage(package);
        QVERIFY(decodePackage(bytes).package);
        package.items.append({.id = "101", .kind = PackageItem::Scope, .path = "docs/"});
        QVERIFY(!decodePackage(encodePackage(package)).package);
        bytes = bytes.leftJustified(256 * 1024, ' ');
        QVERIFY(decodePackage(bytes).package);
        QTemporaryDir dir;
        const auto path = dir.filePath("package.json");
        QVERIFY(savePackage(path, bytes).isEmpty());
        QVERIFY(!savePackage(path, bytes + " ").isEmpty());
        QVERIFY(!savePackage(dir.path(), bytes).isEmpty());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), bytes);
        file.close();
        QVERIFY(loadPackage(path, dir.path()).package);
        QVERIFY(file.open(QIODevice::Append));
        QCOMPARE(file.write(" "), 1);
        file.close();
        QVERIFY(!loadPackage(path, dir.path()).package);
    }

    void selectionIsPerWindowAndStable() {
        PackageInbox inbox;
        const auto package = sample();
        QVERIFY(inbox.include(package, {"2", "4"}));
        QCOMPARE(inbox.items.size(), 2);
        QVERIFY(inbox.include(package, {"2"}));
        QCOMPARE(inbox.items.size(), 2);
        auto changed = package;
        changed.items[1].line = 3;
        QVERIFY(!inbox.include(changed, {"2"}));
        QCOMPARE(inbox.items.first().item.line, 2);
        PackageInbox other;
        QVERIFY(other.include(changed, {"2"}));
        QCOMPARE(other.items.first().item.line, 3);
        inbox.items.removeFirst();
        QVERIFY(inbox.include(package, {"2"}));
        QCOMPARE(inbox.items.size(), 2);
    }

    void renamedAndRepeatedLinesNeedConfirmation() {
        auto item = sample().items[1];
        item.tree = QString(40, u'b');
        const QMap<QString, QString> local{{"src/b.py", "one\ncap\nthree\ncap\n"}};
        const QString source = "old\ncap";
        QVERIFY(resolveAnchor(item, "old", source, local).isEmpty());
        const auto candidates = resolveAnchor(item, item.tree, source, local);
        QCOMPARE(candidates.size(), 2);
        QCOMPARE(candidates.last().path, QString("src/b.py"));
        QCOMPARE(candidates.last().line, 4);
        item.deleted = true;
        QVERIFY(resolveAnchor(item, item.tree, source, local).isEmpty());
        item.deleted = false;
        QVERIFY(resolveAnchor(item, item.tree, source, {{"src/a.py", "one\nthree"}}).isEmpty());
    }

    void onlyTheChosenSourceProvidesContext() {
        QTemporaryDir storage;
        QVERIFY(storage.isValid());
        TestRepo original, local;
        original.init();
        local.init();
        original.write("old.py", "first\nrefund = min(total, paid)\n");
        local.write("new.py", "refund = min(total, paid)\nsecond\nrefund = min(total, paid)\n");
        QString error;
        const auto from = openCheckpointStore(original.context(), storage.path(), &error);
        const auto to = openCheckpointStore(local.context(), storage.path(), &error);
        QVERIFY2(from.isValid() && to.isValid(), qPrintable(error));
        auto item = sample().items[1];
        item.path = "old.py";
        item.tree = snapshotTree(from, &error);
        QVERIFY2(!item.tree.isEmpty(), qPrintable(error));
        QVERIFY(recordCheckpoint(from, item.tree, Checkpoint::Kind::Automatic));
        original.write("old.py", "first\nrefund = total\n");
        const auto result = searchAnchors(item, to, original.dir.path(), {});
        QVERIFY(result.matchedSource);
        QCOMPARE(result.candidates.size(), 2);
        QCOMPARE(result.candidates.last().path, QString("new.py"));
        QCOMPARE(result.candidates.last().line, 3);
        const auto wrong = searchAnchors(item, to, local.dir.path(), "new.py");
        QVERIFY(!wrong.matchedSource);
        QVERIFY(wrong.candidates.isEmpty());
        QVERIFY(wrong.files.contains("new.py"));
    }
};

QTEST_GUILESS_MAIN(TestHandoffPackage)
#include "test_handoff_package.moc"
