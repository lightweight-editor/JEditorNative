// 練習資料和實際試跑、三棵樹的接手流程一起驗證，避免指南中的範例失效。
// Check the documented exercise against real trials and three worktrees so the example stays usable.
#include "core/IntegrationDraft.h"
#include "core/RunConfig.h"
#include "core/SequencePackage.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/ReviewPanel.h"
#include "ui/SequenceRuns.h"
#include "ui/SequenceTransfer.h"
#include "ui/TestsPanel.h"

#include "RestoreWorkingDirectory.h"

#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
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

void selectAssignment(je::TestsPanel& panel, const QString& root, je::SequenceLink& selected) {
    auto* runs = panel.sequences();
    je::SequenceTransfer read(&panel, runs, 0);
    auto* report = read.findChild<QComboBox*>("sequenceReport");
    auto* choices = read.findChild<QComboBox*>("sequenceChoice");
    auto* apply = read.findChild<QPushButton*>("sequenceConfirm");
    QVERIFY(report && choices && apply);
    const auto one = root + "/handoffs/cache/";
    const auto two = root + "/handoffs/regression/";
    const auto original = QStringLiteral("handoff.json");
    const auto orderFile = QStringLiteral("sequence.json");
    report->setCurrentIndex(1);
    read.openFiles({one + original, one + orderFile});
    QTRY_VERIFY_WITH_TIMEOUT(report->isEnabled(), kTimeoutMs);
    QCOMPARE(choices->count(), 3);
    QVERIFY(apply->isEnabled());
    const auto first = read.link();
    QVERIFY(first.present() && first.source.id.startsWith("refund-cache-"));
    auto* summary = read.findChild<QLabel*>("sequenceSummary");
    QVERIFY(summary && summary->text().contains("billing.py"));
    auto* details = read.findChild<QPlainTextEdit*>("sequenceTask");
    QVERIFY(details && details->isReadOnly() && details->isEnabled());
    const auto task = details->toPlainText();
    QVERIFY(task.contains("Protected · test_order.py"));
    QVERIFY(task.contains("Scope · billing.py"));
    QVERIFY(task.contains(order.nodes.first()) && task.contains(order.nodes.last()));
    read.openFiles({two + orderFile, one + original});
    QTRY_VERIFY_WITH_TIMEOUT(report->isEnabled(), kTimeoutMs);
    QCOMPARE(read.link().source, first.source);
    QCOMPARE(read.link().attachment, first.attachment);
    QCOMPARE(details->toPlainText(), task);
    emit runs->changed();
    QVERIFY(!apply->isEnabled());
    read.openFiles({two + orderFile, two + original});
    QTRY_VERIFY_WITH_TIMEOUT(report->isEnabled(), kTimeoutMs);
    QVERIFY(apply->isEnabled());
    QVERIFY(summary->text().contains("test_order.py"));
    QVERIFY(!summary->text().contains("billing.py"));
    QVERIFY(details->toPlainText().contains("Protected · billing.py"));
    QVERIFY(details->toPlainText().contains("Scope · test_order.py"));
    QVERIFY(details->toPlainText().contains("report the failure before the fix."));
    choices->setCurrentIndex(1);
    QVERIFY(read.link().source.id.startsWith("refund-regression-"));
    QVERIFY(order.sameRequest(read.link().requested));
    apply->click();
    QTRY_COMPARE_WITH_TIMEOUT(read.result(), QDialog::Accepted, kTimeoutMs);
    selected = read.link();
    QVERIFY(runs->history().isEmpty() && !runs->busy());
}

void verifyFix(je::TestsPanel& panel, const je::SequenceSample& before) {
    auto* runs = panel.sequences();
    QVERIFY(runs->openTrial(before.trial.session));
    auto* run = panel.findChild<QPushButton*>("sequenceRun");
    QVERIFY(run && run->isEnabled());
    run->click();
    QTRY_VERIFY_WITH_TIMEOUT(!runs->busy() && runs->history().first().trial.session != before.trial.session, kTimeoutMs);
    const auto after = runs->history().first().trial;
    QCOMPARE(runs->history().first().link.source, before.link.source);
    QCOMPARE(runs->history().first().link.attachment, before.link.attachment);
    QCOMPARE(runs->history().first().link.index, before.link.index);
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

void selectFirstTestHint(je::ReviewPanel* panel, int changedFiles) {
    QVERIFY(panel);
    QTRY_VERIFY_WITH_TIMEOUT(panel->hasShownDifference(), kTimeoutMs);
    QCOMPARE(panel->review().files.size(), changedFiles);
    QSignalSpy shown(panel, &je::ReviewPanel::differenceShown);
    QTest::keyClick(panel, Qt::Key_H);
    QTRY_VERIFY_WITH_TIMEOUT(!shown.isEmpty(), kTimeoutMs);
    QCOMPARE(panel->currentFile(), 1);
}

}  // namespace

class TestAgentRehearsal : public QObject {
    Q_OBJECT
private slots:
    void restoreLostTestKeepsTheNewReceiptTest() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python) || QStandardPaths::findExecutable("git").isEmpty()) QSKIP("requires python and git");
        QTemporaryDir sandbox;
        QVERIFY(sandbox.isValid());
        const auto root = sandbox.filePath("lost test");
        QProcess prepare;
        prepare.start(python, {QStringLiteral(JEDITOR_REHEARSAL_SCRIPT), root, "--lost-test"});
        QVERIFY(prepare.waitForFinished(kTimeoutMs));
        QVERIFY2(!prepare.exitCode(), prepare.readAllStandardError().constData());
        const auto check = root + "/test_00_shipping.py";
        const auto receipt = root + "/test_10_receipt.py";
        const auto charge = root + "/shipping.py";
        const auto added = je::readCopy(receipt);
        const auto broken = je::readCopy(charge);
        QVERIFY(added.contains("test_收據") && broken.contains("total > 50"));
        QVERIFY(!je::readCopy(check).contains("test_免運"));
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.show();
        window.startWith(root);
        window.showReview();
        auto* panel = window.findChild<je::ReviewPanel*>();
        selectFirstTestHint(panel, 3);
        if (QTest::currentTestFailed()) return;
        const auto file = panel->review().files.at(panel->currentFile());
        QCOMPARE(file.change.path, QString("test_00_shipping.py"));
        QCOMPARE(file.hints.size(), 1);
        QCOMPARE(file.hints.first().kind, je::ReviewHint::Kind::RemovedTest);
        QCOMPARE(file.hints.first().line, 3);
        QVERIFY(file.hints.first().text.contains("test_免運"));
        auto* hints = panel->findChild<QListWidget*>("reviewHints");
        QVERIFY(hints && hints->currentItem() && hints->currentItem()->text().contains("test_免運"));
        QTest::keyClick(panel, Qt::Key_R);
        QTRY_VERIFY_WITH_TIMEOUT(je::readCopy(check).contains("def test_免運():\n    assert shipping(50) == 0"), kTimeoutMs);
        QCOMPARE(je::readCopy(receipt), added);
        QCOMPARE(je::readCopy(charge), broken);
        QTRY_VERIFY_WITH_TIMEOUT(!panel->isLoading() && panel->review().files.size() == 2, kTimeoutMs);
        QVERIFY(hints->findItems("test_免運", Qt::MatchContains).isEmpty());
    }

    void shippingReviewFindsAndRestoresOnlyTheSkip() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python) || QStandardPaths::findExecutable("git").isEmpty()) QSKIP("requires python and git");
        QTemporaryDir sandbox;
        QVERIFY(sandbox.isValid());
        const auto root = sandbox.filePath("shipping demo");
        QProcess prepare;
        prepare.start(python, {QStringLiteral(JEDITOR_REHEARSAL_SCRIPT), root, "--shipping"});
        QVERIFY(prepare.waitForFinished(kTimeoutMs));
        QVERIFY2(!prepare.exitCode(), prepare.readAllStandardError().constData());
        const auto check = root + "/test_shipping.py";
        const auto charge = root + "/shipping.py";
        const auto skipped = je::readCopy(check);
        const auto broken = je::readCopy(charge);
        QVERIFY(skipped.contains("@pytest.mark.skip"));
        QVERIFY(broken.contains("total > FREE_AT"));
        const RestoreWorkingDirectory restore;
        je::MainWindow window;
        window.show();
        window.startWith(root);
        window.showReview();
        auto* panel = window.findChild<je::ReviewPanel*>();
        selectFirstTestHint(panel, 2);
        if (QTest::currentTestFailed()) return;
        const auto file = panel->review().files.at(panel->currentFile());
        QCOMPARE(file.change.path, QString("test_shipping.py"));
        QCOMPARE(file.hints.size(), 1);
        QCOMPARE(file.hints.first().kind, je::ReviewHint::Kind::SkippedTest);
        QSignalSpy messages(panel, &je::ReviewPanel::message);
        QTest::keyClick(panel, Qt::Key_R);
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 1, kTimeoutMs);
        const auto enabled = QByteArray(skipped).replace("@pytest.mark.skip\n", "");
        QCOMPARE(je::readCopy(check), enabled);
        QCOMPARE(je::readCopy(charge), broken);
        QTRY_VERIFY_WITH_TIMEOUT(!panel->isLoading() && panel->review().files.value(1).hints.isEmpty(), kTimeoutMs);
        QTest::keyClick(panel, Qt::Key_U);
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 2, kTimeoutMs);
        QCOMPARE(je::readCopy(check), skipped);
        QCOMPARE(je::readCopy(charge), broken);
        QTRY_COMPARE_WITH_TIMEOUT(panel->review().files.value(1).hints.size(), 1, kTimeoutMs);
    }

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
        je::SequenceLink selected;
        selectAssignment(panel, root, selected);
        if (QTest::currentTestFailed()) return;
        const auto schedule = je::decodeSequence(je::readCopy(root + "/handoffs/regression/sequence.json"));
        QVERIFY2(schedule.package, qPrintable(schedule.error));
        const auto& plans = schedule.package->orders;
        QCOMPARE(plans.size(), 3);
        for (const int index : {0, 2}) {
            QVERIFY(runs->run(source, plans.at(index)));
            QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeoutMs);
            QCOMPARE(runs->history().first().trial.status(), je::TrialStatus::Passed);
        }
        QCOMPARE(je::reference(*schedule.package), selected.attachment);
        QVERIFY(runs->run(source, selected.local, selected));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeoutMs);
        const auto before = runs->history().first();
        QCOMPARE(before.trial.status(), je::TrialStatus::FailedTarget);
        QCOMPARE(before.link.source, selected.source);
        QCOMPARE(before.link.attachment, selected.attachment);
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
