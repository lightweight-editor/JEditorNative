#include "core/Checkpoints.h"
#include "ui/TestsPanel.h"
#include "ui/SequenceRuns.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QStandardPaths>

#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTimer>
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
        QVERIFY(runs->run(source, plan));
        panel.resetHandoffProject();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeout);
        QVERIFY(runs->history().isEmpty());
        QVERIFY(!runs->run(source, plan));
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
        auto changed = samples.at(2).trial;
        changed.evidence[0].conditions.testDigest = "different";
        QVERIFY(!samples.at(2).trial.sameFailure(changed));
        trials->remove(samples.at(2).trial.session);
        QVERIFY(!trials->current(samples.at(2).trial.session, samples.at(2).trial.tree));
        QPointer<QDialog> view = panel.findChild<QDialog*>("sequenceDialog");
        panel.resetHandoffProject();
        QVERIFY(!view || !view->isVisible());
    }
};

QTEST_MAIN(TestSequenceWorkflow)
#include "test_sequence_workflow.moc"
