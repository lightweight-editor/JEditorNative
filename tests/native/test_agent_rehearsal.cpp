// 練習資料和實際試跑、三棵樹的接手流程一起驗證，避免指南中的範例失效。
// Check the documented exercise against real trials and three worktrees so the example stays usable.
#include "core/IntegrationDraft.h"
#include "core/RunConfig.h"
#include "core/SequencePackage.h"
#include "ui/CodeEditor.h"
#include "ui/SequenceRuns.h"
#include "ui/TestsPanel.h"

#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 60000;
const je::SequencePlan order{{"test_order.py::test_currency", "test_order.py::test_refund[demo-17]"}, 1};

je::RunCommand command(const QString& folder, const QString& python) {
    je::RunConfig config;
    config.kind = je::RunConfig::Kind::Pytest;
    config.target = "test_order.py";
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("PYTEST_DISABLE_PLUGIN_AUTOLOAD", "1");
    environment.insert("PYTHONDONTWRITEBYTECODE", "1");
    return je::buildRunCommand(config, folder, python, environment);
}

QList<je::IntegrationSelection> selections(const je::WorktreeComparison& pair) {
    const auto analysis = je::analyzeOverlaps(pair, {}, true);
    QList<je::IntegrationSelection> selected;
    for (qsizetype row = 0; row < analysis.size(); ++row) {
        for (const auto& part : analysis.at(row).segments) {
            if (part.left.text != part.base.text) selected.append({row, false, part});
            if (part.right.text != part.base.text) selected.append({row, true, part});
        }
    }
    return selected;
}

void applyAndUndo(const je::AdoptionFile& file, bool keepLocalCase) {
    je::CodeEditor editor;
    QString error;
    QVERIFY2(editor.loadFile(file.path, &error), qPrintable(error));
    if (keepLocalCase) {
        auto cursor = editor.document()->find("def test_currency");
        QVERIFY(!cursor.isNull());
        cursor.setPosition(cursor.selectionStart());
        cursor.insertText("def test_local():\n    assert refund_currency('local') == 'TWD'\n\n\n");
    }
    const auto original = editor.currentText();
    const auto plan = je::planAdoption(file.inputs, original);
    QVERIFY2(!plan.edits.isEmpty(), qPrintable(plan.error));
    QVERIFY(editor.applyAdoption(file, editor.textRevision(), plan.edits));
    QCOMPARE(editor.currentText(), plan.preview);
    editor.undo();
    QCOMPARE(editor.currentText(), original);
    editor.redo();
    QCOMPARE(editor.currentText(), plan.preview);
    if (keepLocalCase) QVERIFY(editor.currentText().contains("def test_local"));
    QVERIFY2(editor.save(&error), qPrintable(error));
}

void adoptBoth(const QString& root, const QString& store) {
    const auto pair = je::compareWorktrees(root + "/cache", root + "/regression", store, {});
    QVERIFY2(pair.error.isEmpty(), qPrintable(pair.error));
    QCOMPARE(pair.rows.size(), 2);
    const auto selected = selections(pair);
    je::IntegrationReport previous;
    for (const auto& path : {QStringLiteral("billing.py"), QStringLiteral("test_order.py")}) {
        const auto check = je::checkIntegration(pair, selected, root + "/integration", store, previous, {});
        QVERIFY2(check.error.isEmpty(), qPrintable(check.error));
        QList<je::ChangeRef> refs;
        for (const auto& item : check.report.items) {
            if (item.path == path) refs.append(je::changeRef(check.report, item));
        }
        QVERIFY(!refs.isEmpty());
        const auto file = je::readAdoptionFile(pair, check, selected, refs, {});
        QVERIFY2(file.error.isEmpty(), qPrintable(file.error));
        applyAndUndo(file, path == "test_order.py");
        if (QTest::currentTestFailed()) return;
        previous = check.report;
    }
    const auto saved = je::checkIntegration(pair, selected, root + "/integration", store, previous, {});
    QVERIFY2(saved.error.isEmpty(), qPrintable(saved.error));
    QCOMPARE(saved.report.items.size(), selected.size());
    for (const auto& item : saved.report.items) QCOMPARE(item.status, je::IntegrationStatus::Same);
}

void verifyFix(je::TestsPanel& panel, const je::SequenceSample& before) {
    auto* runs = panel.sequences();
    QVERIFY(runs->run(before, order));
    QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeoutMs);
    const auto after = runs->history().first().trial;
    QCOMPARE(after.status(), je::TrialStatus::Passed);
    QVERIFY(after.tree != before.trial.tree);
    je::SequenceRule rule{before.trial.session, after.session};
    QVERIFY(!runs->review(rule, after.tree).gaps.isEmpty());
    QVERIFY(runs->runFull(before));
    QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeoutMs);
    const auto full = panel.session(0);
    QVERIFY(full && !full->subset && full->complete);
    QCOMPARE(full->cases.size(), 4);
    const auto review = runs->review(rule, after.tree);
    QVERIFY(!review.gaps.isEmpty());
    QVERIFY2(!review.confirmation.isEmpty(), qPrintable(review.details.join('\n')));
    rule.reviewed = review.confirmation;
    QVERIFY(runs->review(rule, after.tree).gaps.isEmpty());
}

}  // namespace

class TestAgentRehearsal : public QObject {
    Q_OBJECT
private slots:
    void assignmentFilesOnlyMatchTheirOwnSequence() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python) || QStandardPaths::findExecutable("git").isEmpty()) QSKIP("requires python and git");
        QTemporaryDir sandbox;
        QVERIFY(sandbox.isValid());
        const auto root = sandbox.filePath("refund team");
        QProcess prepare;
        prepare.start(python, {QStringLiteral(JEDITOR_REHEARSAL_SCRIPT), root, "--for-agents"});
        QVERIFY(prepare.waitForFinished(kTimeoutMs));
        QVERIFY2(!prepare.exitCode(), prepare.readAllStandardError().constData());
        std::optional<je::HandoffPackage> previous;
        for (const auto& role : {QStringLiteral("cache"), QStringLiteral("regression")}) {
            const auto folder = root + "/handoffs/" + role;
            const auto path = folder + "/handoff.json";
            const auto handoff = je::loadPackage(path, root + '/' + role);
            QVERIFY2(handoff.package, qPrintable(handoff.error));
            QVERIFY(handoff.missing.isEmpty());
            const auto& source = *handoff.package;
            QCOMPARE(je::encodePackage(source), je::readCopy(path));
            QCOMPARE(source.items.size(), 5);
            je::PackageInbox inbox;
            QVERIFY(inbox.include(source, {"isolation", "currency", "refund", "edit", "review"}));
            const auto sequence = je::decodeSequence(je::readCopy(folder + "/sequence.json"));
            QVERIFY2(sequence.package, qPrintable(sequence.error));
            const auto& pack = *sequence.package;
            QVERIFY(je::sequenceMismatch(source, pack).isEmpty());
            QCOMPARE(pack.orders.size(), 3);
            QVERIFY(order.single().sameRequest(pack.orders.at(0)));
            QVERIFY(order.sameRequest(pack.orders.at(1)));
            const je::SequencePlan reversed{{order.nodes.last(), order.nodes.first()}, 0};
            QVERIFY(reversed.sameRequest(pack.orders.at(2)));
            for (const auto& plan : pack.orders) {
                QVERIFY(je::mapSequence(plan, {}, {order.nodes.first(), order.nodes.last()}));
            }
            if (previous) QVERIFY(!je::sequenceMismatch(*previous, pack).isEmpty());
            auto changed = source;
            changed.items.last().text += " changed";
            QVERIFY(!je::sequenceMismatch(changed, pack).isEmpty());
            previous = source;
        }
    }

    void reproduceAndAdoptBothChanges() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python) || QStandardPaths::findExecutable("git").isEmpty()) QSKIP("requires pytest and git");
        QTemporaryDir sandbox, store;
        QVERIFY(sandbox.isValid() && store.isValid());
        QProcess prepare;
        prepare.start(python, {"-c", "import pytest"});
        if (!prepare.waitForFinished(kTimeoutMs) || prepare.exitCode()) QSKIP("requires pytest");
        const auto root = sandbox.filePath("refund demo");
        prepare.start(python, {QStringLiteral(JEDITOR_REHEARSAL_SCRIPT), root});
        QVERIFY(prepare.waitForFinished(kTimeoutMs));
        QVERIFY2(!prepare.exitCode(), prepare.readAllStandardError().constData());
        const auto folder = root + "/integration";
        je::CheckpointQueue queue(store.path());
        queue.setProject(folder);
        je::TestsPanel panel;
        panel.setHandoffChecks(&queue, [] { return false; });
        panel.run("Refund", command(folder, python));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        auto* runs = panel.sequences();
        QVERIFY(!runs->reports().isEmpty());
        const auto source = runs->reports().first();
        const auto schedule = je::decodeSequence(je::readCopy(root + "/handoffs/cache/sequence.json"));
        QVERIFY2(schedule.package, qPrintable(schedule.error));
        const auto& plans = schedule.package->orders;
        QCOMPARE(plans.size(), 3);
        for (const int index : {0, 2}) {
            QVERIFY(runs->run(source, plans.at(index)));
            QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeoutMs);
            QCOMPARE(runs->history().first().trial.status(), je::TrialStatus::Passed);
        }
        QVERIFY(runs->run(source, plans.at(1)));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeoutMs);
        const auto before = runs->history().first();
        QCOMPARE(before.trial.status(), je::TrialStatus::FailedTarget);
        adoptBoth(root, store.path());
        if (QTest::currentTestFailed()) return;
        verifyFix(panel, before);
        QProcess index;
        index.start("git", {"-C", folder, "diff", "--cached", "--quiet"});
        QVERIFY(index.waitForFinished(kTimeoutMs));
        QCOMPARE(index.exitCode(), 0);
    }
};

QTEST_MAIN(TestAgentRehearsal)
#include "test_agent_rehearsal.moc"
