#include "ChooseDialogFile.h"
#include "WorkflowFixture.h"
#include "WorkflowAdoption.h"

#include "core/Settings.h"
#include "ui/SequenceRuns.h"

using namespace je;
using namespace workflow_fixture;

namespace {

void fileDialog(QObject* owner, const QString& path, const QString& next = {}) {
    whenModal(owner, "file", [owner, path, next](QDialog* dialog) {
        auto* picker = qobject_cast<QFileDialog*>(dialog);
        if (!next.isEmpty()) fileDialog(owner, next);
        QVERIFY2(chooseDialogFile(picker, path), qPrintable(path));
    });
}

void bindAndStart(Window& w, const QString& filename, int check) {
    const auto read = readWorkflowFile(QStringLiteral(JEDITOR_WORKFLOW_EXAMPLES "/") + filename, w.project);
    QVERIFY2(read.plan, qPrintable(read.error));
    RunConfig suite;
    suite.name = "Refund tests";
    suite.kind = RunConfig::Kind::Pytest;
    suite.target = "test_order.py";
    suite.environment = "PYTEST_DISABLE_PLUGIN_AUTOLOAD=1;PYTHONDONTWRITEBYTECODE=1";
    w.context.configs = {suite};
    w.preview(*read.plan);
    chooseStep(w, check);
    auto* configs = w.board->findChild<QComboBox*>("workflowConfig");
    const int index = configs->findData(suite.name);
    QVERIFY(index > 0);
    configs->setCurrentIndex(index);
    w.start();
    QVERIFY(w.run().attempts.isEmpty());
}

void runCheck(Window& w, const QString& action, int check = 3) {
    chooseStep(w, check);
    auto* checks = w.board->findChild<WorkflowChecks*>();
    auto* actions = w.board->findChild<QComboBox*>("workflowCheckAction");
    auto* details = w.board->findChild<QPlainTextEdit*>("workflowCheckDetails");
    auto* preview = w.button("workflowPreviewCheck");
    auto* confirm = w.button("workflowConfirmCheck");
    const auto index = actions->findData(action);
    QVERIFY2(index >= 0, qPrintable(action + " " + details->toPlainText()));
    actions->setCurrentIndex(index);
    QSignalSpy finished(checks, &WorkflowChecks::settled);
    const auto attempts = w.run().attempts.size();
    QVERIFY(preview->isEnabled());
    preview->click();
    QTRY_VERIFY_WITH_TIMEOUT(!checks->busy(), kWait);
    QVERIFY2(confirm->isEnabled(), qPrintable(details->toPlainText()));
    QCOMPARE(w.run().attempts.size(), attempts);
    confirm->click();
    QTRY_VERIFY_WITH_TIMEOUT(!checks->busy() && w.button("workflowResample")->isEnabled(), kWait);
    QCOMPARE(w.run().attempts.size(), attempts + 1);
    const auto& attempt = w.run().attempts.last();
    QVERIFY2(finished.size() == 1, qPrintable(w.status()));
    QCOMPARE(finished.first().at(1).toString(), attempt.id);
    QVERIFY2(attempt.result.outcome == WorkflowOutcome::Passed, qPrintable(action + " " + w.status()));
}

void agreeScopes(QDialog* dialog) {
    auto* issues = dialog->findChild<QTreeWidget*>("scopeIssues");
    QCOMPARE(issues->topLevelItemCount(), 2);
    for (int i = 0; i < 2; ++i) {
        issues->setCurrentItem(issues->topLevelItem(i));
        auto* actions = dialog->findChild<QComboBox*>("scopeAction");
        QCOMPARE(actions->count(), 2);
        actions->setCurrentIndex(1);
        auto* apply = dialog->findChild<QPushButton*>("scopeApply");
        QVERIFY(apply->isEnabled());
        apply->click();
    }
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
}

void prepareTogether(Window& w) {
    chooseStep(w, 0);
    whenModal(w.board.get(), "workflowChooseStage", [](QDialog* dialog) {
        auto* tasks = dialog->findChild<QListWidget*>("workflowStageSteps");
        QCOMPARE(tasks->count(), 2);
        tasks->item(1)->setCheckState(Qt::Checked);
        dialog->accept();
    });
    whenModal(w.board.get(), "teamName", [](QDialog* plan) {
        whenModal(plan, "scopeIssues", agreeScopes);
        plan->findChild<QPushButton*>("teamScopes")->click();
        plan->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
    });
    w.action("workflowStage")->trigger();
    auto* link = w.board->findChild<WorkflowLink*>();
    QTRY_VERIFY_WITH_TIMEOUT(link->linked("cache") && link->issues("cache").isEmpty(), kWait);
    QVERIFY(link->issues("regression").isEmpty());
    w.handoff->reject();
    resample(w);
}

void sendPacket(Window& w, const QString& path) {
    const auto count = w.run().attempts.size();
    const auto step = w.steps->currentItem()->text(0);
    whenModal(w.board.get(), "choice", [](QDialog* dialog) {
        const auto* choice = qobject_cast<QInputDialog*>(dialog);
        QCOMPARE(choice->textValue(), QString("reproduce"));
        dialog->accept();
    });
    whenModal(w.board.get(), "workflowPacketPreview", [&w, path](QDialog* dialog) {
        const auto contents = dialog->findChild<QPlainTextEdit*>("workflowPacketText")->toPlainText();
        QVERIFY(contents.contains("test_order.py::test_refund[demo-17]"));
        QVERIFY(!contents.contains(w.project));
        fileDialog(w.board.get(), path, path + ".sequence.json");
        dialog->accept();
    });
    QVERIFY(w.action("workflowPacket")->isEnabled());
    w.action("workflowPacket")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(w.button("workflowResample")->isEnabled(), kWait);
    QVERIFY2(w.run().attempts.size() == count + 1, qPrintable(w.status()));
    const auto* delivery = w.run().last(step);
    QVERIFY(delivery);
    QCOMPARE(delivery->result.outcome, WorkflowOutcome::Shared);
    QCOMPARE(delivery->result.receipt, 0);
    QVERIFY2(QFileInfo::exists(path + ".sequence.json"), qPrintable(w.status()));
    QVERIFY(!w.accept->isEnabled());
}

void changedWorkPlanCancelsExport(Window& w, const QString& path) {
    const auto count = w.run().attempts.size();
    auto* link = w.board->findChild<WorkflowLink*>();
    whenModal(w.board.get(), "choice", [](QDialog* dialog) { dialog->accept(); });
    whenModal(w.board.get(), "workflowPacketPreview", [&](QDialog* dialog) {
        QVERIFY(link->canRetire());
        link->retire();
        fileDialog(w.board.get(), path, path + ".sequence.json");
        dialog->accept();
    });
    w.action("workflowPacket")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(w.button("workflowResample")->isEnabled(), kWait);
    QVERIFY(!link->hasStage());
    QCOMPARE(w.run().attempts.size(), count);
    QVERIFY(!QFileInfo::exists(path));
    QVERIFY(!QFileInfo::exists(path + ".sequence.json"));
}

void receivePacket(Window& peer, const QString& path, const QString& answer) {
    const auto opened = loadPackage(path, peer.project);
    const auto sequence = decodeSequence(readCopy(path + ".sequence.json"));
    QVERIFY2(opened.package, qPrintable(opened.error));
    QVERIFY2(sequence.package, qPrintable(sequence.error));
    QVERIFY(sequenceMismatch(*opened.package, *sequence.package).isEmpty());
    QCOMPARE(sequence.package->orders.size(), 3);
    peer.handoff->openTransfer();
    auto* window = peer.handoff->findChild<QDialog*>("handoffTransfer");
    QVERIFY(window && window->isVisible());
    fileDialog(window, path);
    window->findChild<QPushButton*>("packageOpen")->click();
    if (QTest::currentTestFailed()) return;
    auto* keep = window->findChild<QPushButton*>("packageKeep");
    QTRY_VERIFY_WITH_TIMEOUT(keep->isEnabled(), kWait);
    auto* items = window->findChild<QListWidget*>("packageItems");
    QCOMPARE(items->count(), opened.package->items.size());
    for (int i = 0; i < items->count(); ++i) items->item(i)->setCheckState(Qt::Checked);
    keep->click();
    auto* inbox = window->findChild<QListWidget*>("packageInbox");
    QCOMPARE(inbox->count(), items->count());
    window->reject();
    const ReplySheet reply{.id = workflowId(), .source = reference(*opened.package),
                           .items = {{.id = "isolation", .state = ReplyState::Changed, .note = answer}}};
    const auto issue = saveNewCopy(path + ".reply.json", encodeReply(reply));
    QVERIFY2(issue.isEmpty(), qPrintable(issue));
    QVERIFY(peer.run().id.isEmpty());
}

void matchReply(Window& w, const QString& path) {
    fileDialog(w.board.get(), path + ".reply.json");
    approve(w.board.get());
    QVERIFY(w.action("workflowReply")->isEnabled());
    QCOMPARE(w.primary->text(), w.action("workflowReply")->text());
    w.primary->click();
    QTRY_VERIFY_WITH_TIMEOUT(w.button("workflowResample")->isEnabled(), kWait);
    QVERIFY2(w.status().contains("Reply matched"), qPrintable(w.status()));
    QCOMPARE(w.primary->text(), w.action("workflowTake")->text());
    QVERIFY(!w.accept->isEnabled());
}

}  // namespace

class TestWorkflowRefund : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    }

    void independentReviewUsesItsOwnInputAndFullRun() {
        Window w;
        write(w.root.filePath("billing.py"), "currency = 'TWD'\n");
        write(w.root.filePath("test_order.py"), "def test_refund():\n    assert True\n");
        whenModal(w.board.get(), "workflowInputs", [](QDialog* dialog) {
            dialog->findChild<QLineEdit*>("workflowInput_focus")->setText("two customers");
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        bindAndStart(w, "review.workflow.json", 1);
        if (QTest::currentTestFailed()) return;
        QCOMPARE(w.board->issues().size(), 1);
        chooseStep(w, 0);
        const auto file = w.config.filePath("review.json");
        whenModal(w.board.get(), "workflowPacketPreview", [&](QDialog* dialog) {
            auto* preview = dialog->findChild<QPlainTextEdit*>("workflowPacketText");
            QVERIFY(preview->toPlainText().contains("two customers"));
            QVERIFY(preview->toPlainText().contains("Review independently"));
            fileDialog(w.board.get(), file);
            dialog->accept();
        });
        w.action("workflowPacket")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(w.button("workflowResample")->isEnabled(), kWait);
        const auto opened = loadPackage(file, w.project);
        QVERIFY2(opened.package, qPrintable(opened.error));
        const ReplySheet reply{.id = workflowId(), .source = reference(*opened.package), .items = {
            {.id = "coverage", .state = ReplyState::Unneeded, .note = "Only one case", .path = "test_order.py", .line = 1, .lines = 1}}};
        QVERIFY(saveNewCopy(file + ".reply.json", encodeReply(reply)).isEmpty());
        matchReply(w, file);
        if (QTest::currentTestFailed()) return;
        approve(w.board.get());
        w.primary->click();
        QTRY_VERIFY_WITH_TIMEOUT(w.button("workflowResample")->isEnabled(), kWait);
        QVERIFY(!w.accept->isEnabled());
        confirm(w, 0);
        if (QTest::currentTestFailed()) return;
        runCheck(w, "full", 1);
        if (QTest::currentTestFailed()) return;
        QTRY_VERIFY_WITH_TIMEOUT(w.accept->isEnabled(), kWait);
        approve(w.board.get());
        w.accept->click();
        QTRY_COMPARE_WITH_TIMEOUT(w.run().status, WorkflowStatus::Accepted, kWait);
        QVERIFY(!encodeWorkflowRun(w.run()).contains("two customers"));
    }

    void threeWorktreesFromBeforeToAcceptance() {
        QTemporaryDir dir;
        const auto work = dir.filePath("refund team");
        QProcess prepare;
        prepare.start(qEnvironmentVariable("JEDITOR_TEST_PYTHON"), {QStringLiteral(JEDITOR_REHEARSAL_SCRIPT), work});
        QVERIFY(prepare.waitForFinished(kWait));
        QVERIFY2(!prepare.exitCode(), prepare.readAllStandardError().constData());
        Window w(work + "/integration");
        Window cache(work + "/cache");
        Window tests(work + "/regression");
        bindAndStart(w, "refund.workflow.yaml", 3);
        if (QTest::currentTestFailed()) return;
        const auto issues = w.board->issues();
        QCOMPARE(issues.size(), 2);
        QVERIFY(issues.first().key.endsWith("/cache"));
        QVERIFY(issues.last().key.endsWith("/regression"));
        for (const auto* action : {"discover", "single", "control", "before"}) {
            runCheck(w, action);
            if (QTest::currentTestFailed()) return;
        }
        QCOMPARE(w.tests.sequences()->history().first().trial.status(), TrialStatus::FailedTarget);
        prepareTogether(w);
        if (QTest::currentTestFailed()) return;
        changedWorkPlanCancelsExport(w, dir.filePath("previous-team.json"));
        if (QTest::currentTestFailed()) return;
        prepareTogether(w);
        if (QTest::currentTestFailed()) return;
        const auto first = dir.filePath("cache.json");
        const auto second = dir.filePath("regression.json");
        for (int index : {0, 1}) {
            chooseStep(w, index);
            const auto path = index ? second : first;
            if (index) {
                QVERIFY(QFile::rename(first + ".reply.json", first + ".saved"));
                resample(w);
                QVERIFY(w.steps->topLevelItem(0)->text(1).contains("missing"));
            }
            sendPacket(w, path);
            if (QTest::currentTestFailed()) return;
            receivePacket(index ? tests : cache, path, index ? "Fails before the fix" : "Separate caches");
            if (QTest::currentTestFailed()) return;
            if (index) {
                QVERIFY(QFile::rename(first + ".saved", first + ".reply.json"));
                resample(w);
                QVERIFY(!w.steps->topLevelItem(0)->text(1).contains("missing"));
            }
            matchReply(w, path);
            if (QTest::currentTestFailed()) return;
            confirmOwner(w, true);
            if (QTest::currentTestFailed()) return;
            confirm(w, index);
            if (QTest::currentTestFailed()) return;
        }
        QVERIFY(!w.accept->isEnabled());
        IntegrationReport report;
        workflow_fixture::adoptBoth(work, configDirectory() + "/checkpoints", &report);
        if (QTest::currentTestFailed()) return;
        inspectReport(w, report);
        QVERIFY(report.tree != w.run().initialTree);
        for (int index : {0, 1}) {
            chooseStep(w, index);
            confirmOwner(w, false);
            if (QTest::currentTestFailed()) return;
            confirm(w, index);
            if (QTest::currentTestFailed()) return;
        }
        confirm(w, 2);
        if (QTest::currentTestFailed()) return;
        finishChecks(w, report);
    }

private:
    void finishChecks(Window& w, const IntegrationReport& report) {
        runCheck(w, "after");
        if (QTest::currentTestFailed()) return;
        QVERIFY(!w.accept->isEnabled());
        runCheck(w, "full");
        if (QTest::currentTestFailed()) return;
        QVERIFY(!w.accept->isEnabled());
        auto* review = w.button("workflowReviewCheck");
        QVERIFY(review->isEnabled());
        review->click();
        QTRY_VERIFY_WITH_TIMEOUT(w.accept->isEnabled(), kWait);
        recheckSources(w, report);
        if (QTest::currentTestFailed()) return;
        approve(w.board.get());
        w.accept->click();
        QTRY_COMPARE_WITH_TIMEOUT(w.run().status, WorkflowStatus::Accepted, kWait);
        QCOMPARE(w.run().acceptedTree, report.tree);
        QCOMPARE(w.tests.session(0)->cases.size(), 3);
    }

    void recheckSources(Window& w, const IntegrationReport& report) {
        const auto verified = workflowStateName(WorkflowState::Complete);
        auto otherRange = report;
        for (auto& item : otherRange.items) {
            if (item.path == "test_order.py") ++item.targetStart;
        }
        inspectReport(w, otherRange);
        QVERIFY(!w.accept->isEnabled());
        QCOMPARE(w.steps->topLevelItem(0)->text(1), verified);
        QVERIFY(w.steps->topLevelItem(1)->text(1) != verified);
        auto missingSide = report;
        missingSide.items.removeIf([](const auto& item) { return item.path == "test_order.py"; });
        inspectReport(w, missingSide);
        QVERIFY(!w.accept->isEnabled());
        QVERIFY(!w.board->issues().isEmpty());
        inspectReport(w, report);
        QVERIFY(w.accept->isEnabled());
        const auto testPath = report.roots.at(1).path + "/test_order.py";
        const auto original = readCopy(testPath);
        QVERIFY(!original.isEmpty());
        approve(w.board.get(), [=] { write(testPath, original + "\n# additional case\n"); });
        w.accept->click();
        QTRY_VERIFY_WITH_TIMEOUT(w.button("workflowResample")->isEnabled(), kWait);
        QCOMPARE(w.run().status, WorkflowStatus::Active);
        QVERIFY(!w.accept->isEnabled());
        QCOMPARE(w.steps->topLevelItem(0)->text(1), verified);
        QVERIFY(w.steps->topLevelItem(1)->text(1) != verified);
        QVERIFY(w.steps->topLevelItem(2)->text(1) != verified);
        write(testPath, original);
        resample(w);
        QVERIFY(w.accept->isEnabled());
    }
};

QTEST_MAIN(TestWorkflowRefund)
#include "test_workflow_refund.moc"
