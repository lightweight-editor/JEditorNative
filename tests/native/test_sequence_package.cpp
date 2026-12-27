#include "core/SequencePackage.h"

#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

using namespace je;

namespace {
const QString step = "tests/a.py::test_setup[TWD]";
const QString target = "tests/a.py::test_refund";

HandoffPackage original() {
    HandoffPackage source;
    source.id = "task-1";
    PackageItem item{"c1", PackageItem::Criterion};
    item.text = "Works after setup";
    source.items.append(item);
    return source;
}

SequencePackage example() {
    return {"seq-1", reference(original()), "c1", {{{"T1", target, "T1"}, 1}, {{target}, 0}}};
}
}  // namespace

class TestSequencePackage : public QObject {
    Q_OBJECT

private slots:
    void exactSourceAndOrder() {
        const auto package = example();
        auto decoded = decodeSequence(encodeSequence(package));
        QVERIFY2(decoded.package, qPrintable(decoded.error));
        QCOMPARE(reference(*decoded.package), reference(package));
        QVERIFY(sequenceMismatch(original(), *decoded.package).isEmpty());
        QCOMPARE(decoded.package->orders.first().nodes, QStringList({"T1", target, "T1"}));
        QCOMPARE(decoded.package->orders.first().target, 1);
        auto changed = original();
        changed.items[0].text.append(" now");
        QVERIFY(!sequenceMismatch(changed, package).isEmpty());
        changed.items[0].kind = PackageItem::Test;
        decoded.package->source = reference(changed);
        QVERIFY(!sequenceMismatch(changed, *decoded.package).isEmpty());
        auto other = package;
        other.orders[0].target = 0;
        QVERIFY(reference(package) != reference(other));
    }

    void loadASelectedPairInEitherOrder() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto handoff = dir.filePath("task 甲.json");
        const auto attachment = dir.filePath("order.json");
        const auto other = dir.filePath("task 乙.json");
        QVERIFY(savePackage(handoff, encodePackage(original())).isEmpty());
        const auto bytes = encodeSequence(example());
        QVERIFY(saveNewCopy(attachment, bytes).isEmpty());
        auto changed = original();
        changed.items.first().text.append(" again");
        QVERIFY(savePackage(other, encodePackage(changed)).isEmpty());
        for (const QStringList& paths : {QStringList{attachment, handoff}, QStringList{handoff, attachment}}) {
            const auto result = loadSequenceFiles(paths, dir.path());
            QVERIFY2(result.package && result.handoff, qPrintable(result.error));
            QCOMPARE(result.sourcePath, handoff);
            QCOMPARE(result.attachmentPath, attachment);
            QCOMPARE(result.bytes, bytes);
            QCOMPARE(reference(*result.package), reference(example()));
            QCOMPARE(*result.handoff, original());
        }
        const auto single = loadSequenceFiles({attachment}, dir.path());
        QVERIFY(single.package && !single.handoff && single.sourcePath.isEmpty());
        for (const auto& paths : QList<QStringList>{{}, {attachment, other}, {attachment, handoff, other},
                                                   {attachment, attachment}, {other, handoff}, {handoff}, {attachment, other + ".missing"}}) {
            const auto result = loadSequenceFiles(paths, dir.path());
            QVERIFY(!result.error.isEmpty());
            QVERIFY(!result.package && !result.handoff && result.bytes.isEmpty());
        }
    }

    void aliasesApplyToEveryOccurrence() {
        const auto orders = maskSequences({{{step, target, step}, 1}, {{step, target}, 1}}, {target});
        QCOMPARE(orders[0].nodes, QStringList({"T1", target, "T1"}));
        QCOMPARE(orders[1].nodes, QStringList({"T1", target}));
        QVERIFY(!mapSequence(orders[0], {}, {step, target}));
        QVERIFY(!mapSequence(orders[0], {{"T1", step}}, {target}));
        QVERIFY(!mapSequence(orders[0], {{"T1", target}}, {target}));
        const auto local = mapSequence(orders[0], {{"T1", step}}, {step, target});
        QVERIFY(local);
        QCOMPARE(local->nodes, QStringList({step, target, step}));
        QCOMPARE(local->target, 1);
        const QString variant = "tests/a.py::test_setup[USD]";
        QVERIFY(!mapSequence({{step}, 0}, {}, {variant}));
        QVERIFY(mapSequence({{step}, 0}, {{step, variant}}, {variant}));
    }

    void rejectExecutableAndLossyFields() {
        const auto bytes = encodeSequence(example());
        for (const auto& field : {QByteArray("\"id\":\"extra\","), QByteArray("\"command\":\"run\","),
                                  QByteArray("\"env\":{},"), QByteArray("\"terminal\":1,")}) {
            auto tampered = bytes;
            QVERIFY(!decodeSequence(tampered.insert(1, field)).package);
        }
        QVERIFY(!decodeSequence(bytes + QByteArray(65536, ' ')).package);
        QVERIFY(!decodeSequence(bytes + '\xFF').package);
        for (const QString& node : QStringList{"T0", "T01", "T151", "../a.py::x", ".git/a.py::x", "--version",
                                               "C:/x.py::x", "/tmp/x.py::x", "a.py::x\nbad", "a.py::x\x1b"}) {
            auto bad = example();
            bad.orders[0].nodes[0] = node;
            QVERIFY2(!decodeSequence(encodeSequence(bad)).package, qPrintable(node));
        }
    }

    void limitsAndNewCopies() {
        auto package = example();
        package.orders = {{{}, -1}};
        QVERIFY(!decodeSequence(encodeSequence(package)).package);
        package.orders = QList<SequencePlan>(3, SequencePlan{QStringList(50, "T1"), 49});
        const auto bytes = encodeSequence(package);
        QVERIFY(decodeSequence(bytes).package);
        package.orders[0].target = 50;
        QVERIFY(!decodeSequence(encodeSequence(package)).package);
        package.orders[0].nodes.append("T2");
        QVERIFY(!decodeSequence(encodeSequence(package)).package);
        package.orders[0] = package.orders[1];
        package.orders.append(package.orders[1]);
        QVERIFY(!decodeSequence(encodeSequence(package)).package);
        QTemporaryDir dir;
        const auto path = dir.filePath("one.json");
        QVERIFY(!savePendingCopy(path, bytes, std::atomic_bool{true}).isEmpty());
        QVERIFY(!QFileInfo::exists(path));
        QVERIFY(saveNewCopy(path, bytes).isEmpty());
        QVERIFY(!saveNewCopy(path, encodeSequence(example())).isEmpty());
        QCOMPARE(readCopy(path), bytes);
    }
};

QTEST_GUILESS_MAIN(TestSequencePackage)
#include "test_sequence_package.moc"
