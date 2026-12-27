#include "core/Checkpoints.h"
#include "core/BreakpointStore.h"
#include "ui/SharedDebug.h"
#include "ui/DebugSession.h"
#include "ui/DebugPanel.h"
#include "ui/TestsPanel.h"
#include "ui/SequenceRuns.h"
#include "ui/SequenceTransfer.h"
#include "ui/CaseSequenceDialog.h"

#include "ui/SequenceCheckDialog.h"

#include <QCheckBox>
#include <QMessageBox>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QDialogButtonBox>
#include <QPlainTextEdit>
#include <QFutureWatcher>
#include <QProcess>
#include <QStandardPaths>

#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTimer>
#include <QTextDocumentFragment>
#include <QTreeWidget>
#include <QtTest>

namespace {

constexpr int kTimeout = 60000;
const QString currency = "test_order.py::test_currency";
const QString refund = "test_order.py::test_refund";

void writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
}

je::RunCommand fixture(const QString& root) {
    je::RunConfig config;
    config.kind = je::RunConfig::Kind::Pytest;
    config.target = "test_order.py";
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("PYTEST_DISABLE_PLUGIN_AUTOLOAD", "1");
    env.insert("PYTHONDONTWRITEBYTECODE", "1");
    return je::buildRunCommand(config, root, qEnvironmentVariable("JEDITOR_TEST_PYTHON"), env);
}

bool dropJson(QDialog& dialog, const QList<QUrl>& urls, Qt::DropActions actions = Qt::CopyAction) {
    QMimeData data;
    data.setUrls(urls);
    QDragEnterEvent enter(QPoint(5, 5), actions, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&dialog, &enter);
    if (!enter.isAccepted()) return false;
    QDropEvent drop(QPointF(5, 5), actions, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&dialog, &drop);
    return drop.isAccepted() && drop.dropAction() == Qt::CopyAction;
}

void checkDebugPreview(je::TestsPanel& panel, const je::SequenceSample& source) {
    je::BreakpointStore points;
    je::DebugSession debug(&points);
    je::DebugPanel variables(&debug);
    je::SharedDebug shared(&debug, &variables);
    panel.setSharedDebug(&shared);
    const int initial = panel.session(0)->id;
    const int count = static_cast<int>(panel.sequences()->history().size());
    je::RunCommand request;
    QObject::connect(&panel, &je::TestsPanel::debugLineRequested, &debug,
                     [&](const je::RunCommand& command, const QString&, int) { request = command; });
    panel.sequences()->debug(source, source.trial.plan);
    auto* start = panel.findChild<QPushButton*>("sequenceDebugStart");
    QVERIFY(start && start->isEnabled());
    QVERIFY(request.orderedCases.isEmpty());
    start->click();
    QVERIFY(!start->isEnabled());
    QTRY_COMPARE_WITH_TIMEOUT(request.orderedCases.size(), 2, kTimeout);
    QCOMPARE(request.targetCase, source.trial.plan.target);
    QVERIFY(request.orderedCases.at(0).endsWith(currency));
    QVERIFY(request.orderedCases.at(1).endsWith(refund));
    QCOMPARE(panel.session(0)->id, initial);
    QCOMPARE(panel.sequences()->history().size(), count);
    panel.setSharedDebug(nullptr);
}

void checkChangedFiles(je::SequenceTransfer& read, je::SequenceRuns* runs, const je::HandoffPackage& task,
                       const QString& source, const QString& attachment) {
    const auto linked = read.link();
    auto* apply = read.findChild<QPushButton*>("sequenceConfirm");
    auto* report = read.findChild<QComboBox*>("sequenceReport");
    const auto originalCopy = je::readCopy(attachment);
    auto altered = je::decodeSequence(originalCopy).package;
    QVERIFY(altered);
    altered->orders[0].target = 0;
    writeFile(attachment, je::encodeSequence(*altered));
    apply->click();
    QTRY_VERIFY_WITH_TIMEOUT(report->isEnabled(), kTimeout);
    QVERIFY(!apply->isEnabled() && read.result() != QDialog::Accepted);
    read.openAttachment(attachment);
    QTRY_VERIFY_WITH_TIMEOUT(report->isEnabled(), kTimeout);
    QCOMPARE(read.link().attachment, linked.attachment);
    QCOMPARE(read.link().requested.target, 1);
    emit runs->changed();
    QVERIFY(!apply->isEnabled());
    writeFile(attachment, originalCopy);
    read.openAttachment(attachment);
    QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), kTimeout);
    QCOMPARE(read.link().local.nodes, linked.local.nodes);
    auto different = task;
    different.items.first().text = "Changed";
    writeFile(source, je::encodePackage(different));
    apply->click();
    QTRY_VERIFY_WITH_TIMEOUT(report->isEnabled(), kTimeout);
    QVERIFY(!apply->isEnabled() && read.result() != QDialog::Accepted);
    read.openHandoff(source);
    QTRY_VERIFY_WITH_TIMEOUT(report->isEnabled(), kTimeout);
    QCOMPARE(read.link().source, je::reference(task));
    emit runs->changed();
    QVERIFY(!apply->isEnabled());
}

void checkAttachment(je::TestsPanel& panel, const je::SequenceSample& sample) {
    QTemporaryDir files;
    je::HandoffPackage task;
    task.id = "task1";
    je::PackageItem check{"a1", je::PackageItem::Criterion};
    check.text = "Check order";
    task.items.append(check);
    const auto source = files.filePath("task.json");
    const auto attachment = files.filePath("order.json");
    QVERIFY(je::savePackage(source, je::encodePackage(task)).isEmpty());
    const int initial = panel.session(0)->id;
    auto* runs = panel.sequences();
    je::SequenceTransfer write(&panel, runs, sample.trial.session);
    write.openHandoff(source);
    auto* confirm = write.findChild<QPushButton*>("sequenceConfirm");
    QTRY_VERIFY_WITH_TIMEOUT(confirm->isEnabled(), kTimeout);
    auto* names = write.findChild<QTreeWidget*>("sequenceDisclose");
    QVERIFY(names && names->topLevelItemCount() == 2);
    auto* preview = write.findChild<QPlainTextEdit*>("sequenceJson");
    QVERIFY(!preview->toPlainText().contains("test_order"));
    names->topLevelItem(1)->setCheckState(0, Qt::Checked);
    QVERIFY(preview->toPlainText().contains(refund));
    QVERIFY(!preview->toPlainText().contains(currency));
    write.saveAttachment(attachment);
    QTRY_COMPARE_WITH_TIMEOUT(write.result(), QDialog::Accepted, kTimeout);

    je::SequenceTransfer read(&panel, runs, 0);
    read.openAttachment(attachment);
    auto* rows = read.findChild<QTreeWidget*>("sequenceMapping");
    QTRY_COMPARE_WITH_TIMEOUT(rows->topLevelItemCount(), 2, kTimeout);
    auto* apply = read.findChild<QPushButton*>("sequenceConfirm");
    QVERIFY(!apply->isEnabled());
    read.openHandoff(source);
    auto* report = read.findChild<QComboBox*>("sequenceReport");
    QTRY_VERIFY_WITH_TIMEOUT(report->isEnabled(), kTimeout);
    report->setCurrentIndex(1);
    QVERIFY(!apply->isEnabled());
    auto* match = read.findChild<QComboBox*>("sequenceReplacement");
    QVERIFY(match && match->findText(currency) > 0);
    match->setCurrentIndex(match->findText(currency));
    emit match->activated(match->currentIndex());
    QVERIFY(apply->isEnabled());
    const auto linked = read.link();
    QVERIFY(linked.present() && linked.variant(linked.local));
    QCOMPARE(linked.local.nodes, QStringList({currency, refund}));
    QCOMPARE(linked.requested.nodes, QStringList({"T1", refund}));
    auto changedTarget = sample.trial;
    changedTarget.plan.target = 0;
    QVERIFY(je::sequenceObservation(linked, changedTarget, nullptr).isEmpty());
    const auto text = je::sequenceObservation(linked, sample.trial, &sample.trial);
    QVERIFY(!text.contains("test_order"));
    QVERIFY(text.contains(QString::fromLatin1(linked.attachment.digest.toHex())));
    checkChangedFiles(read, runs, task, source, attachment);
    QCOMPARE(panel.session(0)->id, initial);
    QVERIFY(!panel.isRunning());
}

void confirmRule(je::SequenceRuns* runs, je::SequenceRule& rule, const QString& tree) {
    QDialog parent;
    QList<je::SequenceRule> rules;
    int open = 0;
    bool reviewed = false;
    QTimer::singleShot(0, &parent, [&] {
        auto* dialog = parent.findChild<QDialog*>("orderRequirements");
        auto* choices = dialog->findChild<QComboBox*>("orderAfter");
        choices->setCurrentIndex(choices->findData(rule.after));
        emit choices->activated(choices->currentIndex());
        auto* confirm = dialog->findChild<QPushButton*>("orderConfirm");
        if (!confirm || !confirm->isEnabled()) return dialog->reject();
        QTimer::singleShot(0, dialog, [] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                box->button(QMessageBox::Yes)->click();
        });
        confirm->click();
        reviewed = !confirm->isEnabled();
        dialog->findChild<QPushButton*>("orderSave")->click();
    });
    QVERIFY(je::reviewOrders(&parent, runs, rules, tree, rule.before, open));
    QVERIFY(reviewed);
    QCOMPARE(rules.size(), 1);
    QCOMPARE(rules.first().before, rule.before);
    QCOMPARE(rules.first().after, rule.after);
    rule = rules.first();
}

void checkTransfer(je::TestsPanel& panel, const QString& tree) {
    auto* rerun = panel.findChild<QToolButton*>("rerunHandoff");
    QVERIFY(rerun && rerun->isEnabled());
    rerun->click();
    QTRY_VERIFY_WITH_TIMEOUT(panel.handoffVerified(1, tree), kTimeout);
    QCOMPARE(panel.localHandoff(1, {currency}), 0);
    const int local = panel.localHandoff(1, {refund});
    QVERIFY(local < 0);
    QCOMPARE(panel.handoffTargets(local), QStringList{refund});
    QVERIFY(!panel.handoffVerified(local, tree));
    QVERIFY(panel.handoffSummary(local).isEmpty());
    rerun->click();
    QTRY_VERIFY_WITH_TIMEOUT(panel.handoffVerified(local, tree), kTimeout);
    panel.reassignHandoff(2, local, {refund});
    QVERIFY(!panel.handoffVerified(2, tree));
    QVERIFY(panel.handoffSummary(2).isEmpty());
    panel.forgetHandoff(local);
    QVERIFY(panel.handoffTargets(local).isEmpty());
    QCOMPARE(panel.handoffTargets(2), QStringList{refund});
    QVERIFY(panel.handoffVerified(1, tree));
}

void checkDraftPreview(je::TestsPanel& panel, int session) {
    auto* open = panel.findChild<QPushButton*>("sequenceHandoff");
    QVERIFY(open);
    QSignalSpy drafted(panel.sequences(), &je::SequenceRuns::draftRequested);
    bool safe = false;
    QTimer::singleShot(0, &panel, [&] {
        auto* view = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!view) return;
        auto* preview = view->findChild<QPlainTextEdit*>("sequenceDraftPreview");
        auto* split = view->findChild<QCheckBox*>("sequenceSplit");
        auto* include = view->findChild<QCheckBox*>("sequenceIncludeNodes");
        auto* request = view->findChild<QCheckBox*>("sequenceIncludeRequest");
        if (preview && split && include && request) {
            const auto initial = preview->toPlainText();
            split->setChecked(true);
            include->setChecked(true);
            safe = initial.contains("T2") && !initial.contains(refund) && preview->toPlainText().contains(refund);
            request->setChecked(false);
            safe &= !preview->toPlainText().contains(refund);
            include->setChecked(false);
            request->setChecked(true);
        }
        view->accept();
    });
    open->click();
    QVERIFY(safe);
    QCOMPARE(drafted.size(), 1);
    QCOMPARE(drafted.first().at(0).toInt(), session);
    QVERIFY(!drafted.first().at(1).toString().contains(currency));
    QVERIFY(drafted.first().at(2).toBool());
}

void visitCounterexample(je::TestsPanel& panel, int passed, int failed) {
    auto* runs = panel.sequences();
    QVERIFY(runs->openTrial(passed));
    auto* tabs = panel.findChild<QTabWidget*>("sequenceTabs");
    auto* history = panel.findChild<QTreeWidget*>("sequenceTrials");
    auto* view = panel.findChild<QPlainTextEdit*>("sequenceObservation");
    auto* open = panel.findChild<QPushButton*>("sequenceCounterexample");
    auto* preview = panel.findChild<QPlainTextEdit*>("sequencePreview");
    QVERIFY(tabs && history && view && open && preview);
    tabs->setCurrentWidget(history->parentWidget());
    QVERIFY(history->currentItem());
    auto* original = history->currentItem();
    QCOMPARE(original->data(0, Qt::UserRole).toInt(), passed);
    QVERIFY(open->isVisible() && open->isEnabled());
    const auto prepared = preview->toPlainText();
    QSignalSpy started(runs, &je::SequenceRuns::started);
    QTest::keyClick(open, Qt::Key_Space);
    QVERIFY(history->currentItem());
    QCOMPARE(history->currentItem()->data(0, Qt::UserRole).toInt(), failed);
    QCOMPARE(preview->toPlainText(), prepared);
    QCOMPARE(started.size(), 0);
    history->setCurrentItem(original);
    runs->remove(failed);
    QVERIFY(!open->isEnabled());
    QVERIFY(view->toPlainText().contains(QStringLiteral("#%1").arg(failed)));
    QVERIFY(view->toPlainText().contains("Source expired"));
}

void checkTrialHistory(je::TestsPanel& panel, QTreeWidget* history) {
    auto* trials = panel.sequences();
    const auto samples = trials->history();
    QCOMPARE(samples.at(0).trial.status(), je::TrialStatus::Reordered);
    QCOMPARE(samples.at(1).trial.status(), je::TrialStatus::Passed);
    QCOMPARE(samples.at(2).trial.status(), je::TrialStatus::FailedTarget);
    QCOMPARE(samples.at(3).trial.status(), je::TrialStatus::Passed);
    QVERIFY(samples.at(2).trial.sameFailure(samples.at(2).trial));
    QVERIFY(trials->pin(samples.first().trial.session));
    QVERIFY(trials->pin(samples.last().trial.session));
    QVERIFY(!trials->pin(samples.at(1).trial.session));
    const auto text = trials->summary(samples.at(2), false, true, "actual cap");
    QVERIFY(text.contains("T1") && text.contains("T2") && !text.contains("test_order"));
    QVERIFY(trials->summary(samples.at(2), true, false, "").contains(currency));
    history->setCurrentItem(history->topLevelItem(2));
    checkDraftPreview(panel, samples.at(2).trial.session);
    checkAttachment(panel, samples.at(2));
    checkDebugPreview(panel, samples.first());
    auto changed = samples.at(2).trial;
    changed.evidence[0].conditions.testDigest = "different";
    QVERIFY(!samples.at(2).trial.sameFailure(changed));
    trials->remove(samples.at(2).trial.session);
    QVERIFY(!trials->current(samples.at(2).trial.session, samples.at(2).trial.tree));
}

}  // namespace

class TestSequenceWorkflow final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QProcess probe;
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python) || QStandardPaths::findExecutable("git").isEmpty()) QSKIP("requires pytest and git");
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeout) || probe.exitCode()) QSKIP("pytest unavailable");
    }

    void droppedSequencesRespectTheRequiredHandoff() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        je::TestsPanel panel;
        panel.setIntegrationContext([&] { return dir.path(); }, {}, {});
        auto* runs = panel.sequences();
        je::HandoffPackage source;
        source.id = "refund";
        auto& item = source.items.emplaceBack("check", je::PackageItem::Criterion);
        item.text = "Keep the original test";
        const auto task = dir.filePath("handoff.json");
        const auto orders = dir.filePath("orders.JSON");
        const auto taskUrl = QUrl::fromLocalFile(task);
        const auto orderUrl = QUrl::fromLocalFile(orders);
        const je::SequencePackage attached{"orders", je::reference(source), "check", {{{refund}, 0}}};
        writeFile(task, je::encodePackage(source));
        writeFile(orders, je::encodeSequence(attached));
        je::SequenceTransfer dialog(&panel, runs, 0);
        dialog.require(source, "check");
        dialog.show();
        auto* report = dialog.findChild<QComboBox*>("sequenceReport");
        auto* choices = dialog.findChild<QComboBox*>("sequenceChoice");
        auto* preview = dialog.findChild<QPlainTextEdit*>("sequenceJson");
        QVERIFY(report && choices && preview);
        QVERIFY(!dropJson(dialog, {QUrl("https://example.invalid/orders.json")}));
        QVERIFY(!dropJson(dialog, {orderUrl, taskUrl, orderUrl}));
        QVERIFY(!dropJson(dialog, {orderUrl}, Qt::MoveAction));
        QVERIFY(!dropJson(dialog, {QUrl::fromLocalFile(task + ".txt")}));
        QCOMPARE(choices->count(), 0);
        QVERIFY(dropJson(dialog, {taskUrl, orderUrl}, Qt::CopyAction | Qt::MoveAction));
        QTRY_VERIFY_WITH_TIMEOUT(report->isEnabled(), kTimeout);
        QCOMPARE(choices->count(), 1);
        const auto first = preview->toPlainText();
        QVERIFY(first.contains("orders"));
        auto other = attached;
        other.id = "new-orders";
        source.id = "another";
        other.source = je::reference(source);
        writeFile(task, je::encodePackage(source));
        writeFile(orders, je::encodeSequence(other));
        QVERIFY(dropJson(dialog, {orderUrl, taskUrl}));
        QTRY_VERIFY_WITH_TIMEOUT(report->isEnabled(), kTimeout);
        QCOMPARE(preview->toPlainText(), first);
        QVERIFY(!runs->busy() && runs->history().isEmpty());
    }

    void longExecutionOrder() {
        je::TestsPanel panel;
        je::SequenceSample source;
        auto& steps = source.trial.sequence.steps;
        const int total = je::CaseSequence::kMaxSteps;
        for (int i = 0; i < total; ++i) {
            je::CaseStep step;
            step.node = QStringLiteral("test_prices.py::test_currency[%1]").arg(i);
            step.collected = step.started = step.finished = step.reportIndex = i;
            step.setup = step.call = step.teardown = je::CaseOutcome::Passed;
            steps.append(step);
        }
        auto& last = steps.last();
        last.node = QStringLiteral("test_prices.py::test_currency[<b>TWD & CHF</b>]");
        last.call = je::CaseOutcome::Failed;
        last.teardown = je::CaseOutcome::Skipped;
        last.occurrence = 2;
        last.finished = -1;
        je::CaseSequenceDialog dialog(&panel, panel.sequences(), source, total - 1);
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.resize(660, 640);
        dialog.show();
        auto* tree = dialog.findChild<QTreeWidget*>("sequenceSteps");
        QCOMPARE(tree->topLevelItemCount(), total);
        auto* selected = tree->currentItem();
        QCOMPARE(selected, tree->topLevelItem(total - 1));
        const QStringList cells{QString::number(total), QString::number(total), "—", last.node, "2", "Passed", "Failed", "Skipped"};
        for (int i = 0; i < cells.size(); ++i) QCOMPARE(selected->text(i), cells.at(i));
        QCOMPARE(QTextDocumentFragment::fromHtml(selected->toolTip(3)).toPlainText(), last.node);
        auto* details = dialog.findChild<QPlainTextEdit*>("sequenceDetails");
        QVERIFY(details->toPlainText().contains(last.node));
        QTest::keyClick(tree, Qt::Key_Home);
        QCOMPARE(tree->currentItem(), tree->topLevelItem(0));
        QVERIFY(details->toPlainText().contains(steps.first().node));
        QTest::keyClick(tree, Qt::Key_End);
        QCOMPARE(tree->currentItem(), selected);
        QVERIFY(details->toPlainText().contains(last.node));
    }

    void preservePinnedPrerequisites() {
        je::SequencePlan plan{{currency, currency, refund, currency}, 2, {1}};
        QVERIFY(plan.valid());
        const auto a = plan.reduce(true);
        QCOMPARE(a.nodes, QStringList({currency, refund, currency}));
        QCOMPARE(a.required, QSet<int>{0});
        QCOMPARE(a.target, 1);
        QVERIFY(a.sameRequest(a.reduce(true)));
        QVERIFY(a.reductionOf(plan));
        QVERIFY(!a.single().reductionOf(plan));
        QVERIFY(!plan.targetFirst().reductionOf(plan));
        QCOMPARE(plan.single().nodes, QStringList{refund});
        const auto moved = plan.targetFirst();
        QCOMPARE(moved.nodes, QStringList({refund, currency, currency, currency}));
        QCOMPARE(moved.required, QSet<int>{2});
        plan.nodes[0] = "../outside.py::test";
        QVERIFY(!plan.valid());
    }

    void cancelledTrialsAndOldProjects() {
        QTemporaryDir root, store;
        writeFile(root.filePath("test_order.py"), "def test_refund(): pass\n");
        je::CheckpointQueue queue(store.path());
        queue.setProject(root.path());
        je::TestsPanel panel;
        bool unsaved = false;
        panel.setHandoffChecks(&queue, [&] { return unsaved; });
        const auto command = fixture(root.path());
        panel.run("Currency", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeout);
        auto* runs = panel.sequences();
        QVERIFY(!runs->reports().isEmpty());
        const auto source = runs->reports().first();
        const je::SequencePlan plan{{refund}, 0};
        unsaved = true;
        QVERIFY(!runs->run(source, plan));
        unsaved = false;
        QVERIFY(!runs->run(source, {{currency}, 0}));
        QVERIFY(runs->run(source, plan));
        QVERIFY(!runs->run(source, plan));
        runs->stop();
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        QCOMPARE(runs->history().size(), 1);
        QCOMPARE(runs->history().first().trial.status(), je::TrialStatus::Cancelled);
        const auto cancelled = runs->history().first();
        QVERIFY(cancelled.contains(plan));
        const auto stop = connect(&panel, &je::TestsPanel::sessionSettled, runs, &je::SequenceRuns::stop);
        QVERIFY(runs->run(cancelled, plan));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        disconnect(stop);
        QCOMPARE(runs->history().size(), 2);
        QCOMPARE(runs->history().first().trial.status(), je::TrialStatus::Cancelled);
        QVERIFY(runs->run(source, plan));
        panel.resetHandoffProject();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeout);
        QVERIFY(runs->history().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!queue.findChild<QFutureWatcherBase*>(), kTimeout);
        QVERIFY(runs->history().isEmpty());
        QVERIFY(!runs->run(source, plan));
    }

    void takeoverAndExternalImportsStaySeparate() {
        QTemporaryDir root, store;
        writeFile(root.filePath(".gitignore"), ".pytest_cache/\n__pycache__/\n");
        writeFile(root.filePath("test_order.py"), "def test_currency(): pass\ndef test_refund(): pass\n");
        je::CheckpointQueue queue(store.path());
        queue.setProject(root.path());
        je::TestsPanel panel;
        panel.setHandoffChecks(&queue, [] { return false; });
        panel.run("Primary", fixture(root.path()));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeout);
        panel.setHandoff(1, panel.session(0)->id, {refund});
        const int mine = panel.localHandoff(1, {refund});
        QVERIFY(mine < 0);
        const int revision = panel.handoffRevision(mine);
        QVERIFY(panel.reviewExternalTest(currency, "Other assignment", {}));
        QCOMPARE(panel.handoffTargets(mine), QStringList{refund});
        QCOMPARE(panel.handoffRevision(mine), revision);
        panel.forgetHandoff(mine);
        QVERIFY(panel.findChild<QToolButton*>("rerunHandoff")->isEnabled());
        const int self = panel.localHandoff(1, {refund});
        QVERIFY(self < 0);
        auto* tabs = panel.findChild<QTabWidget*>();
        emit tabs->tabCloseRequested(tabs->currentIndex());
        QCOMPARE(panel.handoffTargets(self), QStringList{refund});
        QCOMPARE(panel.localHandoff(1, {refund}), 0);
        panel.reassignHandoff(2, 1, {refund});
        QVERIFY(panel.handoffTargets(2).isEmpty());
    }

    void takeoverRequiresSecondaryRun() {
        QTemporaryDir root, store;
        writeFile(root.filePath(".gitignore"), ".pytest_cache/\n__pycache__/\n");
        writeFile(root.filePath("test_order.py"), "def test_currency(): pass\ndef test_refund(): pass\n");
        je::CheckpointQueue queue(store.path());
        queue.setProject(root.path());
        je::TestsPanel panel;
        panel.setHandoffChecks(&queue, [] { return false; });
        panel.run("Primary", fixture(root.path()));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeout);
        panel.setHandoff(1, panel.session(0)->id, {refund, currency});
        panel.run("Secondary", fixture(root.path()));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeout);
        QVERIFY(panel.setTestEnvironment(1, refund, panel.session(0)->id, true));
        const int mine = panel.localHandoff(1, {refund});
        QVERIFY(mine < 0);
        panel.findChild<QToolButton*>("rerunHandoff")->click();
        QTRY_VERIFY_WITH_TIMEOUT(panel.handoffSummary(mine).contains("Samples match"), kTimeout);
        const auto tree = panel.handoffObservation(mine, refund)->tree;
        QVERIFY(!panel.handoffVerified(mine, tree));
        panel.planReruns({mine});
        auto* list = panel.findChild<QTreeWidget*>("rerunPlan");
        const auto matches = list->findItems("Secondary", Qt::MatchExactly, 1);
        QCOMPARE(matches.size(), 1);
        list->setCurrentItem(matches.first());
        panel.findChild<QPushButton*>("runGroup")->click();
        QTRY_VERIFY_WITH_TIMEOUT(panel.handoffVerified(mine, tree), kTimeout);
        panel.reassignHandoff(2, mine, {refund});
        panel.findChild<QToolButton*>("rerunHandoff")->click();
        QTRY_VERIFY_WITH_TIMEOUT(panel.handoffSummary(2).contains("Samples match"), kTimeout);
        QVERIFY(!panel.handoffVerified(2, tree));
        QVERIFY(panel.handoffVerified(mine, tree));
        panel.restartHandoff(1, {currency});
        QCOMPARE(panel.handoffTargets(1), QStringList{currency});
        panel.selectHandoff(1);
        panel.findChild<QToolButton*>("rerunHandoff")->click();
        QTRY_VERIFY_WITH_TIMEOUT(panel.handoffVerified(1, tree), kTimeout);
        const int previous = panel.handoffRevision(1);
        panel.restartHandoff(1, {currency});
        QVERIFY(!panel.handoffVerified(1, tree));
        QVERIFY(panel.handoffRevision(1) > previous);
    }

    void requireWholeConfigurationAndChangedTestReview() {
        QTemporaryDir root, store;
        writeFile(root.filePath(".gitignore"), ".pytest_cache/\n__pycache__/\n");
        const auto path = root.filePath("test_order.py");
        writeFile(path, "def test_currency(): pass\ndef test_refund(): assert False\n");
        je::CheckpointQueue queue(store.path());
        queue.setProject(root.path());
        je::TestsPanel panel;
        bool dirty = false;
        panel.setHandoffChecks(&queue, [&] { return dirty; });
        const auto command = fixture(root.path());
        panel.run("Original", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeout);
        auto* runs = panel.sequences();
        QVERIFY(!runs->reports().isEmpty());
        const auto source = runs->reports().first();
        const je::SequencePlan plan{{currency, refund}, 1};
        panel.setHandoff(1, source.trial.session, {refund});
        QVERIFY(runs->run(source, plan));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        const auto before = runs->history().first();
        QCOMPARE(before.trial.status(), je::TrialStatus::FailedTarget);
        writeFile(path, "def test_currency(): pass\ndef test_refund(): assert 1 + 1 == 2\n");
        QVERIFY(runs->run(before, plan));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        const auto after = runs->history().first();
        const auto tree = after.trial.tree;
        QCOMPARE(after.trial.status(), je::TrialStatus::Passed);
        QVERIFY(!tree.isEmpty() && tree != before.trial.tree);
        je::SequenceRule rule{before.trial.session, after.trial.session};
        QVERIFY(!runs->review(rule, tree).gaps.isEmpty());
        QSignalSpy full(runs, &je::SequenceRuns::fullSettled);
        QVERIFY(runs->runFull(before));
        QTRY_COMPARE_WITH_TIMEOUT(full.size(), 1, kTimeout);
        QVERIFY(full.first().last().toBool());
        QCOMPARE(runs->history().size(), 2);
        QVERIFY(!panel.handoffVerified(1, tree));
        confirmRule(runs, rule, tree);
        QVERIFY(!rule.reviewed.isEmpty());
        const auto ready = runs->review(rule, tree);
        QVERIFY2(ready.gaps.isEmpty(), qPrintable(ready.gaps.join('\n')));
        dirty = true;
        QVERIFY(!runs->review(rule, tree).gaps.isEmpty());
        dirty = false;
        checkTransfer(panel, tree);
        QVERIFY(!runs->review(rule, before.trial.tree).gaps.isEmpty());
        runs->remove(before.trial.session);
        QVERIFY(!runs->review(rule, tree).gaps.isEmpty());
    }

    void remembersRemovedFailureOnTheVersionUnderReview() {
        QTemporaryDir root, store;
        writeFile(root.filePath(".gitignore"), ".pytest_cache/\n__pycache__/\n");
        const auto app = root.filePath("billing.py");
        writeFile(app, "revision = 1\n");
        writeFile(root.filePath("test_order.py"),
                  "import os\ndef test_currency(): pass\ndef test_refund(): assert os.path.isfile(os.environ['PASS_FILE'])\n");
        je::CheckpointQueue queue(store.path());
        queue.setProject(root.path());
        je::TestsPanel panel;
        panel.setHandoffChecks(&queue, [] { return false; });
        auto command = fixture(root.path());
        const auto flag = store.filePath("passing");
        command.environment.insert("PASS_FILE", flag);
        panel.run("Refund", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeout);
        auto* runs = panel.sequences();
        QVERIFY(!runs->reports().isEmpty());
        const auto source = runs->reports().first();
        const je::SequencePlan order{{refund}, 0};
        QVERIFY(runs->run(source, order));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        const auto before = runs->history().first();
        QCOMPARE(before.trial.status(), je::TrialStatus::FailedTarget);
        writeFile(app, "revision = 2\n");
        QVERIFY(runs->run(before, order));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        const auto lost = runs->history().first().trial;
        QCOMPARE(lost.status(), je::TrialStatus::FailedTarget);
        QVERIFY(!lost.tree.isEmpty() && lost.tree != before.trial.tree);
        runs->remove(lost.session);
        QCOMPARE(runs->history().size(), 1);
        writeFile(flag, "pass");
        QVERIFY(runs->run(source, {{currency, refund}, 1}));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        QCOMPARE(runs->history().first().counterexample, 0);
        QVERIFY(runs->run(before, order));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        const auto after = runs->history().first();
        QCOMPARE(after.trial.tree, lost.tree);
        QCOMPARE(after.trial.status(), je::TrialStatus::Passed);
        QVERIFY(runs->runFull(before));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        je::SequenceRule rule{before.trial.session, after.trial.session};
        const auto review = runs->review(rule, lost.tree);
        QVERIFY(!review.gaps.isEmpty());
        QCOMPARE(after.counterexample, lost.session);
        QVERIFY(review.details.join('\n').contains("Source expired"));
        QVERIFY(!runs->sample(lost.session).trial.session);
        QVERIFY(!review.confirmation.isEmpty());
        rule.reviewed = review.confirmation;
        QVERIFY(runs->review(rule, lost.tree).gaps.isEmpty());
        runs->remove(0);
        QVERIFY(runs->run(source, order));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        QCOMPARE(runs->history().first().counterexample, 0);
    }

    void counterexampleSurvivesRemoval() {
        QTemporaryDir root, store;
        writeFile(root.filePath(".gitignore"), ".pytest_cache/\n__pycache__/\n");
        writeFile(root.filePath("test_order.py"),
                  "import os\ndef test_refund(): assert os.path.isfile(os.environ['PASS_FILE'])\n");
        je::CheckpointQueue queue(store.path());
        queue.setProject(root.path());
        je::TestsPanel panel;
        panel.setHandoffChecks(&queue, [] { return false; });
        auto command = fixture(root.path());
        const auto flag = store.filePath("now-passing");
        command.environment.insert("PASS_FILE", flag);
        panel.run("Occasional", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeout);
        auto* runs = panel.sequences();
        QVERIFY(!runs->reports().isEmpty());
        const auto source = runs->reports().first();
        for (int i = 0; i < 3; ++i) {
            if (i == 1) writeFile(flag, "pass");
            if (i == 2) QVERIFY(QFile::remove(flag));
            QVERIFY(runs->run(source, {{refund}, 0}));
            QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        }
        const auto history = runs->history();
        const auto tree = history.first().trial.tree;
        const auto failed = history.first().trial.session;
        je::SequenceRule rule{history.last().trial.session, history.at(1).trial.session};
        QCOMPARE(history.at(1).trial.status(), je::TrialStatus::Passed);
        QCOMPARE(history.at(1).counterexample, failed);
        QCOMPARE(runs->failureForReturn(rule, tree).session, failed);
        auto old = rule;
        old.previous = rule.after;
        QCOMPARE(runs->failureForReturn(old, tree).session, 0);
        QCOMPARE(runs->failureForReturn(rule, "different").session, 0);
        visitCounterexample(panel, rule.after, failed);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(runs->failureForReturn(rule, tree).session, 0);
        QCOMPARE(runs->sample(rule.after).counterexample, failed);
        QVERIFY(!runs->review(rule, tree).gaps.isEmpty());
        QVERIFY(runs->review(rule, tree).confirmation.isEmpty());
        QVERIFY(runs->run(source, {{refund}, 0}));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        rule.after = runs->history().first().trial.session;
        QCOMPARE(runs->failureForReturn(rule, tree).session, rule.after);
        writeFile(flag, "pass");
        QVERIFY(runs->run(source, {{refund}, 0}));
        QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        auto passed = rule;
        passed.after = runs->history().first().trial.session;
        QCOMPARE(runs->failureForReturn(passed, tree).session, 0);
        runs->closed(source.console);
        QCOMPARE(runs->failureForReturn(rule, tree).session, 0);
    }

    void selectedFailureIsTheBaseline() {
        QTemporaryDir root, store;
        const auto flag = store.filePath("phase");
        writeFile(root.filePath(".gitignore"), ".pytest_cache/\n__pycache__/\n");
        writeFile(root.filePath("test_order.py"),
                  "import os\ndef test_refund():\n"
                  "    if os.path.exists(os.environ['PHASE']):\n        assert False\n    assert False\n");
        auto command = fixture(root.path());
        command.environment.insert("PHASE", flag);
        je::CheckpointQueue queue(store.path());
        queue.setProject(root.path());
        je::TestsPanel panel;
        panel.setHandoffChecks(&queue, [] { return false; });
        panel.run("Failure", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeout);
        auto* runs = panel.sequences();
        QVERIFY(!runs->reports().isEmpty());
        const auto source = runs->reports().first();
        auto* missing = new je::CaseSequenceDialog(&panel, runs, source, 7);
        QVERIFY(!missing->findChild<QPushButton*>("sequenceRun")->isEnabled());
        delete missing;
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (attempt == 1) writeFile(flag, "B");
            QVERIFY(runs->run(source, {{refund}, 0}));
            QTRY_VERIFY_WITH_TIMEOUT(!runs->busy(), kTimeout);
        }
        QCOMPARE(runs->history().size(), 3);
        const auto& first = runs->history().last();
        QVERIFY(!first.trial.sameFailure(runs->history().first().trial));
        QVERIFY(first.trial.comparable(runs->history().first().trial));
        runs->open(source.console, 0);
        auto* rows = panel.findChild<QTreeWidget*>("sequenceTrials");
        rows->setCurrentItem(rows->topLevelItem(2));
        const auto text = panel.findChild<QPlainTextEdit*>("sequenceObservation")->toPlainText();
        QVERIFY2(text.contains("Same failure 1"), qPrintable(text));
    }

    void rerunInOrder() {
        QTemporaryDir root, store;
        QVERIFY(root.isValid() && store.isValid());
        writeFile(root.filePath(".gitignore"), ".pytest_cache/\n__pycache__/\n");
        writeFile(root.filePath("test_order.py"), "cache = {}\n"
                  "def test_currency(): cache['code'] = 'JPY'\n"
                  "def test_refund(): assert cache.get('code', 'TWD') == 'TWD'\n");
        je::CheckpointQueue queue(store.path());
        queue.setProject(root.path());
        je::TestsPanel panel;
        panel.setHandoffChecks(&queue, [] { return false; });
        panel.run("Currency", fixture(root.path()));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeout);
        const auto initial = panel.session(0);
        QVERIFY(initial && panel.canHandoff(initial->id));
        QCOMPARE(initial->cases.size(), 2);
        QCOMPARE(initial->cases.last().outcome, je::TestCaseResult::Outcome::Failed);
        panel.setHandoff(1, initial->id, {refund});
        const int revision = panel.handoffRevision(1);
        auto* open = panel.findChild<QToolButton*>("sequenceOpen");
        QVERIFY2(open && open->isEnabled(), "No order comparison for the failing refund test");
        open->click();
        auto* steps = panel.findChild<QTreeWidget*>("sequenceSteps");
        QVERIFY(steps);
        QCOMPARE(steps->topLevelItemCount(), 2);
        auto* mode = panel.findChild<QComboBox*>("sequenceMode");
        auto* run = panel.findChild<QPushButton*>("sequenceRun");
        auto* history = panel.findChild<QTreeWidget*>("sequenceTrials");
        QVERIFY(mode && run && history);
        for (int i = 0; i < 4; ++i) {
            if (i == 3) {
                writeFile(root.filePath("conftest.py"), "def pytest_collection_modifyitems(items): items.reverse()\n");
            }
            mode->setCurrentIndex(i == 3 ? 1 : i);
            QVERIFY(run->isEnabled());
            run->click();
            QTRY_COMPARE_WITH_TIMEOUT(history->topLevelItemCount(), i + 1, kTimeout);
            const auto result = panel.session(0);
            QVERIFY(result && result->subset && result->complete);
            QCOMPARE(result->cases.first().nodeId, i == 1 ? currency : refund);
            QCOMPARE(result->cases.size(), i == 0 ? 1 : 2);
            QCOMPARE(panel.handoffRevision(1), revision);
            QVERIFY(!panel.handoffVerified(1, "any"));
        }
        QVERIFY(history->topLevelItem(0)->text(1).contains("order", Qt::CaseInsensitive));
        checkTrialHistory(panel, history);
        QPointer<QDialog> view = panel.findChild<QDialog*>("sequenceDialog");
        QTimer::singleShot(0, &panel, [&panel] { panel.resetHandoffProject(); });
        auto* remove = panel.findChild<QPushButton*>("sequenceClear");
        QVERIFY(remove && open->isEnabled());
        remove->click();
        QVERIFY(!open->isEnabled());
        QVERIFY(!view || !view->isVisible());
    }
};

QTEST_MAIN(TestSequenceWorkflow)
#include "test_sequence_workflow.moc"
