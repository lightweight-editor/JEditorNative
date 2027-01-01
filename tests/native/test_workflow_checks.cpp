#include "core/Checkpoints.h"
#include "core/JsonTranslator.h"
#include "ui/SequenceRuns.h"
#include "ui/TestsPanel.h"
#include "ui/WorkflowChecks.h"

#include <QComboBox>
#include <QLineEdit>
#include <QLayout>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QtTest>

namespace {

using Mode = je::WorkflowCheck::Mode;
constexpr int kTimeout = 60000;
const QString currency = "test_order.py::test_currency";
const QString refund = "test_order.py::test_refund[demo-17]";

void write(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(bytes), bytes.size());
    QVERIFY(file.commit());
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

je::WorkflowDefinition definition(Mode mode) {
    je::WorkflowCheck check{"refund-tests", mode};
    if (mode == Mode::Ordered) check.order = {{currency, refund}, 1};
    return {"refund", "Review", {}, {{"verify", "Check", {}, check}}};
}

struct Window {
    QTemporaryDir root;
    QTemporaryDir privateDir;
    je::CheckpointQueue queue{privateDir.path()};
    je::TestsPanel tests;
    je::WorkflowCheckContext project{je::ProjectLayout(root.path()), {}, qEnvironmentVariable("JEDITOR_TEST_PYTHON")};
    je::WorkflowChecks checks{&tests, [this] { return project; }};
    QSignalSpy launches{&checks, &je::WorkflowChecks::launchRequested};
    QSignalSpy settled{&checks, &je::WorkflowChecks::settled};
    QComboBox* configs = checks.findChild<QComboBox*>("workflowConfig");
    QComboBox* actions = checks.findChild<QComboBox*>("workflowCheckAction");
    QPushButton* preview = checks.findChild<QPushButton*>("workflowPreviewCheck");
    QPushButton* confirm = checks.findChild<QPushButton*>("workflowConfirmCheck");
    QPlainTextEdit* details = checks.findChild<QPlainTextEdit*>("workflowCheckDetails");
    QPushButton* stop = checks.findChild<QPushButton*>("workflowStopCheck");
    QPushButton* review = checks.findChild<QPushButton*>("workflowReviewCheck");
    const QString log = privateDir.filePath("trace.log");
    const QString marker = privateDir.filePath("fail");

    Window() {
        queue.setProject(root.path());
        tests.setHandoffChecks(&queue, [this] { return project.unsaved; });
        tests.setIntegrationContext([this] { return project.layout.root(); }, [] { return QString(); }, [] { return QString(); });
        je::RunConfig script;
        script.name = "translation check";
        script.target = "check.py";
        script.environment = "CHECK_TOKEN=private-value;PYTHONDONTWRITEBYTECODE=1";
        je::RunConfig suite;
        suite.name = "refund suite";
        suite.kind = je::RunConfig::Kind::Pytest;
        suite.environment = "PYTEST_DISABLE_PLUGIN_AUTOLOAD=1;PYTHONDONTWRITEBYTECODE=1";
        suite.parameters = "-q";
        project.configs = {script, suite};
        write(root.filePath(".gitignore"), ".pytest_cache/\n__pycache__/\n");
        write(root.filePath("check.py"), append("main"));
    }

    QByteArray append(const QByteArray& mark) const {
        return "open(r'" + log.toUtf8() + "', 'a').write('" + mark + "')\n";
    }

    void select(Mode mode, bool ready = true, bool active = true) {
        checks.setRun("run", definition(mode));
        checks.selectStep("verify", ready, active);
        QVERIFY(!checks.allBound());
        QVERIFY(configs && preview && confirm && details && stop && review && actions);
        const auto choice = configs->findData(project.configs.at(mode == Mode::Local ? 0 : 1).name);
        QVERIFY(choice > 0);
        configs->setCurrentIndex(choice);
        QVERIFY2(checks.allBound(), qPrintable(checks.bindingProblem()));
    }

    QString tree() {
        QString sampled;
        tests.sample(&tests, [&](const QString& value) { sampled = value; });
        return QTest::qWaitFor([&] { return !sampled.isEmpty(); }, kTimeout) ? sampled : QString();
    }

    je::WorkflowCheckResult verify(const QString& version = {}, const QString& step = "verify") {
        std::optional<je::WorkflowChecks::Results> result;
        checks.verify(version.isEmpty() ? tree() : version, &checks, [&](auto values) { result = std::move(values); });
        if (!QTest::qWaitFor([&] { return result.has_value(); }, kTimeout) || !result->contains(step)) {
            QTest::qFail("Missing check verification", __FILE__, __LINE__);
            return {};
        }
        return result->value(step);
    }

    void request(const QString& action = {}, const QString& step = "verify") {
        if (!action.isEmpty()) {
            const auto index = actions->findData(action);
            QVERIFY2(index >= 0, qPrintable(action));
            actions->setCurrentIndex(index);
        }
        QVERIFY2(preview->isEnabled(), qPrintable(details->toPlainText()));
        const auto previous = launches.size();
        preview->click();
        QVERIFY(!confirm->isEnabled());
        QVERIFY2(QTest::qWaitFor([&] { return confirm->isEnabled() || !checks.busy(); }, kTimeout), "Preview did not finish");
        QCOMPARE(launches.size(), previous);
        QVERIFY2(confirm->isEnabled(), qPrintable(details->toPlainText()));
        confirm->click();
        confirm->click();
        QCOMPARE(launches.size(), previous + 1);
        QCOMPARE(launches.last().at(0).toString(), step);
    }

    void authorize(const QString& version = {}) {
        QVERIFY(!launches.isEmpty());
        const auto token = launches.last().at(2).toULongLong();
        const auto id = QString::number(launches.size());
        checks.authorize(token, id, version.isEmpty() ? tree() : version);
        checks.authorize(token, id, "stale");
    }

    void run(const QString& action = {}, bool success = true, const QString& step = "verify") {
        const auto previous = settled.size();
        request(action, step);
        if (QTest::currentTestFailed()) return;
        authorize();
        QTRY_COMPARE_WITH_TIMEOUT(settled.size(), previous + 1, kTimeout);
        QVERIFY2(settled.last().at(3).toBool() == success, qPrintable(settled.last().at(4).toString()));
        QVERIFY(!checks.busy());
    }

    void refundSources(bool fixed) {
        write(root.filePath("billing.py"), fixed ? "def amount(): return 'TWD'\n" : "def amount(): return currency\ncurrency = 'TWD'\n");
        const QByteArray fixture =
            "import billing, pytest, os\n"
            "def test_currency():\n    billing.currency = 'JPY'\n"
            "@pytest.mark.parametrize('name', ['demo-17'])\n"
            "def test_refund(name):\n    assert billing.amount() == 'TWD'\n"
            "    assert not os.path.exists(r'" + marker.toUtf8() + "')\n";
        write(root.filePath("test_order.py"), fixed ? fixture + "def test_independent_customers(): assert billing.amount() == 'TWD'\n" : fixture);
    }
};

}  // namespace

class WorkflowChecksTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        if (!QFile::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) QSKIP("JEDITOR_TEST_PYTHON is unavailable");
        Q_INIT_RESOURCE(i18n);
    }

    void inactivePreviewIsKeyboardAccessibleInEachLanguage() {
        for (const QString locale : {"en", "zh_TW", "zh_CN", "ja"}) {
            je::JsonTranslator translations;
            if (locale != "en") {
                QVERIFY(translations.loadFile(QString(":/i18n/%1.json").arg(locale)));
                QVERIFY(QCoreApplication::installTranslator(&translations));
            }
            Window w;
            w.select(Mode::Local, true, false);
            w.checks.ensurePolished();
            w.checks.resize(360, 440);
            w.checks.layout()->activate();
            const auto dimensions = [&] {
                return QString("%1 · min %2 · preview %3 · confirm %4 · cancel %5")
                    .arg(locale).arg(w.checks.minimumSizeHint().width()).arg(w.preview->minimumSizeHint().width())
                    .arg(w.confirm->minimumSizeHint().width()).arg(w.stop->minimumSizeHint().width());
            };
            QVERIFY2(w.checks.minimumSizeHint().width() <= 360, qPrintable(dimensions()));
            QVERIFY(w.stop->isHidden());
            QVERIFY(w.preview->focusPolicy() & Qt::TabFocus);
            QVERIFY(w.confirm->focusPolicy() & Qt::TabFocus);
            if (locale != "en") QVERIFY(w.confirm->text() != "Confirm and run");
            QTest::keyClick(w.preview, Qt::Key_Space);
            QTRY_VERIFY_WITH_TIMEOUT(w.details->toPlainText().contains("check.py"), kTimeout);
            w.checks.layout()->activate();
            QVERIFY2(w.checks.minimumSizeHint().width() <= 360, qPrintable(dimensions()));
            QVERIFY(!w.confirm->isEnabled());
            QVERIFY(!w.stop->isHidden());
            QTest::keyClick(w.stop, Qt::Key_Space);
            QVERIFY(w.stop->isHidden());
            QVERIFY(!w.launches.count() && !QFile::exists(w.log));
            if (locale != "en") QCoreApplication::removeTranslator(&translations);
        }
    }

    void selectsSlotsAndRequiresFreshIntent() {
        Window w;
        auto plan = definition(Mode::Local);
        plan.steps << je::WorkflowStep{"also", "Again", {}, *plan.steps.first().check()};
        w.checks.setRun("draft", plan);
        w.checks.selectStep("verify", false, false);
        QVERIFY(!w.checks.allBound());
        w.configs->setCurrentIndex(w.configs->findData(w.project.configs.first().name));
        QVERIFY(w.checks.allBound());
        w.checks.setRun("run", plan, true);
        w.checks.selectStep("also", true, true);
        QVERIFY(w.checks.allBound());
        w.checks.selectStep("verify", true, true);
        w.request();
        QVERIFY(!QFile::exists(w.log));
        QVERIFY(w.details->toPlainText().contains("CHECK_TOKEN"));
        QVERIFY(!w.details->toPlainText().contains("private-value"));
        w.checks.authorize(w.launches.last().at(2).toULongLong(), {}, {});
        QVERIFY(!w.checks.busy());
        QVERIFY(!w.verify().passed);
        w.request();
        w.checks.setActive(false);
        w.authorize();
        QVERIFY(!QFile::exists(w.log));
        w.checks.setActive(true);
        w.run();
        QCOMPARE(read(w.log), "main");
        QVERIFY(w.verify().passed);
        w.checks.setRun("run", plan);
        QVERIFY(!w.checks.allBound());
        QVERIFY(!w.verify().passed);
    }

    void authorizingLaterStepPreservesEarlierVerification() {
        Window w;
        w.refundSources(true);
        auto plan = definition(Mode::Local);
        plan.steps << je::WorkflowStep{"later", "Follow up", {"verify"}, *plan.steps.first().check()};
        w.checks.setRun("run", plan);
        w.checks.selectStep("verify", true, true);
        w.configs->setCurrentIndex(w.configs->findData(w.project.configs.first().name));
        w.run();
        w.checks.selectStep("later", true, true);
        w.request({}, "later");
        const auto version = w.tree();
        w.tests.run("unrelated", je::buildRunCommand(w.project.configs.last(), w.project.layout, w.project.interpreter,
                                                   QProcessEnvironment::systemEnvironment()));
        QTRY_VERIFY_WITH_TIMEOUT(!w.tests.isRunning(), kTimeout);
        const auto earlier = w.verify(version);
        QVERIFY2(earlier.passed, qPrintable(earlier.reason));
        QCOMPARE(earlier.attemptId, QString("1"));
        QVERIFY(w.checks.busy());
        w.authorize(version);
        QTRY_COMPARE_WITH_TIMEOUT(w.settled.size(), 2, kTimeout);
        QVERIFY(w.settled.last().at(3).toBool());
        QCOMPARE(read(w.log), "mainmain");
        QVERIFY(w.verify().passed);
        w.checks.selectStep("verify", true, true);
        w.request();
        QVERIFY(!w.verify().passed);
    }

    void mixedWorkflowKeepsIndependentChecksSeparate() {
        Window w;
        w.refundSources(true);
        je::WorkflowDefinition mixed;
        mixed.steps << je::WorkflowStep{"scope", "Read the changes"}
                    << je::WorkflowStep{"review", "Review", {"scope"}, je::WorkflowHandoff{}}
                    << je::WorkflowStep{"tests", "Run tests", {"review"}, je::WorkflowCheck{"python-tests", Mode::Full}}
                    << je::WorkflowStep{"translations", "Check translations", {"review"}, je::WorkflowCheck{"translations", Mode::Local}};
        w.checks.setRun("draft", mixed);
        w.checks.selectStep("tests", false, false);
        w.configs->setCurrentIndex(w.configs->findData(w.project.configs.last().name));
        QVERIFY(!w.checks.allBound());
        w.checks.selectStep("translations", false, false);
        w.configs->setCurrentIndex(w.configs->findData(w.project.configs.first().name));
        QVERIFY(w.checks.allBound());
        w.checks.setRun("readme-review", mixed, true);
        w.checks.selectStep("tests", true, true);
        w.run("full", true, "tests");
        w.checks.selectStep("translations", true, true);
        w.run("local", true, "translations");
        QVERIFY(w.verify({}, "tests").passed);
        QVERIFY(w.verify({}, "translations").passed);
        w.checks.setActive(false);
        w.configs->setCurrentIndex(0);
        QVERIFY(!w.verify({}, "translations").passed);
        QVERIFY(w.verify({}, "tests").passed);
    }

    void savedVersionAndActualProgramAreBothRequired() {
        Window w;
        w.select(Mode::Local);
        w.request();
        const auto version = w.tree();
        write(w.root.filePath("another.txt"), "changed");
        w.authorize(version);
        QTRY_COMPARE_WITH_TIMEOUT(w.settled.size(), 1, kTimeout);
        QCOMPARE(w.settled.last().at(6).value<je::WorkflowCheckStatus>(), je::WorkflowCheckStatus::NotStarted);
        QVERIFY(!QFile::exists(w.log));
        w.request();
        write(w.root.filePath("check.py"), w.append("modified"));
        w.authorize();
        QTRY_COMPARE_WITH_TIMEOUT(w.settled.size(), 2, kTimeout);
        QVERIFY(!QFile::exists(w.log));
        w.run();
        QCOMPARE(read(w.log), "modified");
        QVERIFY(w.verify().passed);
        const auto previous = w.tree();
        write(w.root.filePath("another.txt"), "edited after sampling");
        QVERIFY(!w.verify(previous).passed);
        write(w.root.filePath("another.txt"), "changed");
        w.project.unsaved = true;
        QVERIFY(!w.verify().passed);
        w.project.unsaved = false;
        w.project.configs.first().parameters = "--new";
        QVERIFY(!w.verify().passed);
        w.project.configs.first().parameters.clear();
        write(w.root.filePath("check.py"), "open('changed.txt', 'w').write('new')\n");
        w.run({}, false);
        QVERIFY(!w.verify().passed);
        QCOMPARE(w.settled.last().at(6).value<je::WorkflowCheckStatus>(), je::WorkflowCheckStatus::Unverified);
        QVERIFY(QFile::exists(w.root.filePath("changed.txt")));
    }

    void aManuallyBoundProgramDoesNotInheritImportedArguments() {
        Window w;
        auto plan = definition(Mode::Local);
        plan.steps.first().goal = "python unwanted.py --upload";
        w.checks.setRun("manual", plan);
        w.checks.selectStep("verify", true, true);
        w.configs->setCurrentIndex(w.configs->findData(-1));
        auto* program = w.checks.findChild<QLineEdit*>("workflowProgram");
        auto* args = w.checks.findChild<QLineEdit*>("workflowArguments");
        QVERIFY(program && args);
        QVERIFY(program->text().isEmpty() && args->text().isEmpty());
        program->setText(w.project.interpreter);
        args->setText("check.py --token private-value");
        w.request();
        QVERIFY(!w.details->toPlainText().contains("unwanted"));
        QVERIFY(!w.details->toPlainText().contains("private-value"));
        w.authorize();
        QTRY_COMPARE_WITH_TIMEOUT(w.settled.size(), 1, kTimeout);
        QCOMPARE(read(w.log), "main");
        QVERIFY(w.verify().passed);
        w.project.remote = true;
        QVERIFY(!w.checks.allBound());
        QVERIFY(!w.verify().passed);
    }

    void projectSwitchInvalidatesPendingLaunch() {
        Window w;
        w.select(Mode::Local);
        w.request();
        const auto token = w.launches.last().at(2).toULongLong();
        w.tests.resetHandoffProject();
        w.select(Mode::Local);
        w.checks.authorize(token, "old", w.tree());
        QVERIFY(!w.checks.busy());
        QVERIFY(!QFile::exists(w.log));
        QVERIFY(!w.verify().passed);
    }

    void aBadBeforeLaunchTaskStopsTheChain() {
        Window w;
        je::BeforeLaunchTask task;
        task.program = w.project.interpreter;
        task.arguments = "prepare.py";
        w.project.configs.first().beforeLaunch << task;
        const auto path = w.root.filePath("prepare.py");
        write(path, w.append("first") + "raise SystemExit(2)\n");
        w.select(Mode::Local);
        w.run({}, false);
        QCOMPARE(read(w.log), "first");
        QCOMPARE(w.settled.last().at(6).value<je::WorkflowCheckStatus>(), je::WorkflowCheckStatus::Failed);
        QVERIFY(!w.verify().passed);
        write(path, w.append("second"));
        w.run();
        QCOMPARE(read(w.log), "firstsecondmain");
        QVERIFY(w.verify().passed);
        write(path, w.append("stop") + "import time\ntime.sleep(60)\n");
        w.request();
        w.authorize();
        QTRY_VERIFY_WITH_TIMEOUT(read(w.log).endsWith("stop"), kTimeout);
        w.stop->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.checks.busy(), kTimeout);
        QCOMPARE(w.settled.last().at(6).value<je::WorkflowCheckStatus>(), je::WorkflowCheckStatus::Cancelled);
        QCOMPARE(read(w.log), "firstsecondmainstop");
        QVERIFY(!w.verify().passed);
    }

    void fullMustBeOurCompletedPassingRun() {
        Window w;
        w.refundSources(false);
        w.select(Mode::Full);
        w.run({}, false);
        QVERIFY(!w.verify().passed);
        w.refundSources(true);
        w.run();
        const auto passed = w.verify();
        QVERIFY2(passed.passed, qPrintable(passed.reason));
        QCOMPARE(passed.attemptId, QString("2"));
        QVERIFY(passed.session > 0);
        QVERIFY(w.tests.consoleForSession(passed.session)->fullPassed());
        w.tests.rerun();
        QTRY_VERIFY_WITH_TIMEOUT(!w.tests.isRunning(), kTimeout);
        QVERIFY(!w.verify().passed);
        write(w.root.filePath("pytest.ini"), "[pytest]\naddopts = -k currency\n");
        w.run({}, false);
        QCOMPARE(w.tests.session(0)->cases.size(), 1);
        QVERIFY(!w.verify().passed);
        write(w.root.filePath("pytest.ini"), "[pytest]\n");
        write(w.root.filePath("test_order.py"), "import pytest\ndef test_skipped(): pytest.skip('skip')\n");
        w.run({}, false);
        QVERIFY(!w.verify().passed);
    }

    void pausingDoesNotKillTheActiveTaskOrStartTheNextOne() {
        Window w;
        je::BeforeLaunchTask task;
        task.program = w.project.interpreter;
        task.arguments = "prepare.py";
        w.project.configs.first().beforeLaunch << task;
        write(w.root.filePath("prepare.py"), w.append("one") + "import time\ntime.sleep(1)\n" + w.append("two"));
        w.select(Mode::Local);
        w.request();
        w.authorize();
        QTRY_VERIFY_WITH_TIMEOUT(read(w.log).startsWith("one"), kTimeout);
        w.checks.setActive(false);
        QTRY_COMPARE_WITH_TIMEOUT(w.settled.size(), 1, kTimeout);
        QCOMPARE(w.settled.first().at(6).value<je::WorkflowCheckStatus>(), je::WorkflowCheckStatus::Cancelled);
        QCOMPARE(read(w.log), "onetwo");
        QVERIFY(!w.verify().passed);
    }

    void newerFailureInAnotherTabRequiresAnotherAuthorizedFullRun() {
        Window w;
        w.refundSources(true);
        w.select(Mode::Full);
        w.run();
        QVERIFY(w.verify().passed);
        write(w.marker, "fail");
        const auto& suite = w.project.configs.last();
        const auto command = je::buildRunCommand(suite, w.project.layout, w.project.interpreter, QProcessEnvironment::systemEnvironment());
        auto other = command;
        other.environment.insert("OTHER_SUITE", "1");
        w.tests.run("other", other);
        QTRY_VERIFY_WITH_TIMEOUT(!w.tests.isRunning(), kTimeout);
        QVERIFY(w.verify().passed);
        w.tests.run("manual", command);
        QTRY_VERIFY_WITH_TIMEOUT(!w.tests.isRunning(), kTimeout);
        const auto failed = w.tests.session(0)->id;
        QVERIFY(w.tests.consoleForSession(failed)->failed());
        QVERIFY(!w.verify().passed);
        auto* reports = w.checks.findChild<QComboBox*>("workflowReports");
        QTRY_VERIFY_WITH_TIMEOUT(reports && reports->findData(failed) >= 0, kTimeout);
        auto* tabs = w.tests.findChild<QTabWidget*>();
        QVERIFY(tabs);
        emit tabs->tabCloseRequested(tabs->currentIndex());
        QVERIFY(QFile::remove(w.marker));
        QVERIFY(!w.verify().passed);
        w.tests.run("manual", command);
        QTRY_VERIFY_WITH_TIMEOUT(!w.tests.isRunning(), kTimeout);
        QVERIFY(!w.verify().passed);
        w.run();
        QVERIFY(w.verify().passed);
    }

    void missingNodesCannotBeExecutedFromImportedNames() {
        Window w;
        write(w.root.filePath("test_order.py"), "def test_currency(): pass\n");
        w.select(Mode::Ordered, false);
        w.run("discover", false);
        QVERIFY(!w.verify().baseline);
        QVERIFY(w.actions->findData("before") < 0);
        QVERIFY(w.tests.sequences()->history().isEmpty());
    }

    void embeddedTestRunnersUseFullLocalReports() {
        Window w;
        auto& suite = w.project.configs.last();
        suite.parameters.clear();
        suite.target = "test_example.py";
        suite.kind = je::RunConfig::Kind::Unittest;
        write(w.root.filePath(suite.target), "import unittest\nclass Example(unittest.TestCase):\n    def test_example(self): pass\n");
        w.select(Mode::Full);
        w.run();
        QVERIFY(w.verify().passed);
        suite.kind = je::RunConfig::Kind::Doctest;
        write(w.root.filePath(suite.target), "\"\"\"\n>>> 2 + 3\n5\n\"\"\"\n");
        QVERIFY(!w.verify().passed);
        w.run();
        QVERIFY(w.verify().passed);
    }

    void orderedNeedsSeparateFailureRerunFullAndHumanReview() {
        Window w;
        w.refundSources(false);
        w.select(Mode::Ordered, false);
        w.run("discover");
        w.run("single");
        QVERIFY(!w.verify().passed);
        w.run("before");
        QVERIFY(w.launches.last().at(1).toBool());
        auto observed = w.verify();
        QVERIFY2(observed.baseline && !observed.passed, qPrintable(observed.reason));
        const auto before = w.tests.sequences()->sample(observed.session);
        QCOMPARE(before.trial.status(), je::TrialStatus::FailedTarget);
        w.refundSources(true);
        w.checks.selectStep("verify", true, true);
        w.request("after");
        QVERIFY(w.verify().baseline);
        w.authorize();
        QTRY_VERIFY_WITH_TIMEOUT(!w.checks.busy(), kTimeout);
        QVERIFY(w.settled.last().at(3).toBool());
        QVERIFY(!w.launches.last().at(1).toBool());
        QVERIFY(!w.verify().passed);
        w.run("full");
        QVERIFY(!w.verify().passed);
        QVERIFY(w.review->isEnabled());
        w.review->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.checks.busy(), kTimeout);
        const auto verified = w.verify();
        QVERIFY2(verified.passed, qPrintable(verified.reason));
        QCOMPARE(verified.attemptId, QString("5"));
        write(w.marker, "fail");
        QVERIFY(w.tests.sequences()->run(before, before.trial.plan));
        QTRY_VERIFY_WITH_TIMEOUT(!w.tests.sequences()->busy(), kTimeout);
        QVERIFY(!w.verify().passed);
        w.tests.sequences()->remove(w.tests.sequences()->history().first().trial.session);
        QVERIFY(!w.verify().passed);
        QVERIFY(QFile::remove(w.marker));
        w.run("after");
        w.run("full");
        QVERIFY(!w.verify().passed);
        w.review->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.checks.busy(), kTimeout);
        QVERIFY(w.verify().passed);
        w.tests.sequences()->remove(before.trial.session);
        QVERIFY(!w.verify().passed);
    }

    void runTheDocumentedRefundExercise() {
        Window w;
        const auto work = w.privateDir.filePath("refund");
        QProcess setup;
        setup.start(w.project.interpreter, {QStringLiteral(JEDITOR_REHEARSAL_SCRIPT), work});
        QVERIFY(setup.waitForFinished(kTimeout));
        QVERIFY2(setup.exitCode() == 0, setup.readAllStandardError().constData());
        const QDir integration(work + "/integration");
        w.project.layout = je::ProjectLayout(integration.path());
        w.project.configs.last().target = "test_order.py";
        w.queue.setProject(integration.path());
        w.select(Mode::Ordered, false);
        w.run("discover");
        w.run("single");
        w.run("control");
        const auto control = w.settled.last().at(5).toInt();
        w.run("before");
        QVERIFY(w.checks.findChild<QComboBox*>("workflowReports")->findData(control) >= 0);
        QVERIFY(w.verify().baseline);
        write(integration.filePath("billing.py"), read(work + "/cache/billing.py"));
        write(integration.filePath("test_order.py"), read(work + "/regression/test_order.py"));
        w.checks.selectStep("verify", true, true);
        w.run("after");
        QCOMPARE(w.tests.session(0)->cases.size(), 2);
        w.run("full");
        QCOMPARE(w.tests.session(0)->cases.size(), 3);
        QVERIFY(!w.verify().passed);
        w.review->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w.checks.busy(), kTimeout);
        const auto result = w.verify();
        QVERIFY2(result.passed, qPrintable(result.reason));
        QSignalSpy show(&w.checks, &je::WorkflowChecks::showTestsRequested);
        w.checks.findChild<QPushButton*>("workflowReport")->click();
        QCOMPARE(show.size(), 1);
        auto* tabs = w.tests.findChild<QTabWidget*>();
        QVERIFY(tabs);
        emit tabs->tabCloseRequested(tabs->currentIndex());
        QVERIFY(!w.verify().passed);
    }
};

QTEST_MAIN(WorkflowChecksTest)
#include "test_workflow_checks.moc"
