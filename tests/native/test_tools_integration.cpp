// 用真正的 pytest 與 git 跑測試執行器與 Git 進階功能；沒有它們時跳過。
// The test runner and the Git extras against real pytest and git; skipped when either is missing.
#include "core/BackgroundTasks.h"
#include "core/Checkpoints.h"
#include "core/GitParse.h"
#include "core/LspTypes.h"
#include "ui/CoveragePanel.h"
#include "core/GitRepository.h"
#include "core/RunConfig.h"
#include "ui/RunPanel.h"
#include "ui/TestsPanel.h"

#include <QComboBox>
#include <QCheckBox>
#include <QClipboard>
#include <QApplication>
#include <QPushButton>
#include <QFile>
#include <QFutureWatcher>
#include <QTabWidget>
#include <QTreeView>
#include <QAbstractItemModelTester>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QTimer>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 60000;

void writeFile(const QString& path, const QByteArray& content) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

bool git(const QString& directory, const QStringList& arguments) {
    QProcess process;
    process.setWorkingDirectory(directory);
    process.start("git", arguments);
    return process.waitForFinished(kTimeoutMs) && process.exitCode() == 0;
}

int countLeaves(QTreeWidgetItem* item) {
    if (item->childCount() == 0) {
        return item == item->treeWidget()->invisibleRootItem() ? 0 : 1;
    }
    int total = 0;
    for (int i = 0; i < item->childCount(); ++i) {
        total += countLeaves(item->child(i));
    }
    return total;
}

}  // namespace

class TestToolsIntegration : public QObject {
    Q_OBJECT

private slots:
    void cancellingOneTaskLeavesTheOtherConsoleAlive() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("no test Python");
        }
        je::RunPanel runs;
        const je::RunCommand command{python, {"-c", "import time; time.sleep(90)"}, {}, QProcessEnvironment::systemEnvironment()};
        auto& tasks = je::BackgroundTasks::instance();
        runs.run("first", command);
        runs.run("second", command);
        const auto active = tasks.active();
        QCOMPARE(active.size(), 2);
        QVERIFY(active[0].title.contains("first"));
        tasks.cancel(active[0].id);
        QTRY_COMPARE_WITH_TIMEOUT(runs.runningTitles(), QStringList{"second"}, kTimeoutMs);
        QTRY_COMPARE(tasks.active().size(), 1);
        tasks.cancel(active[1].id);
        QTRY_VERIFY_WITH_TIMEOUT(!runs.isRunning(), kTimeoutMs);
        QTRY_VERIFY(tasks.active().isEmpty());
    }

    void coverageTracksParallelRunsAndUpdatesOneResultOnRerun() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty()) {
            QSKIP("no test Python");
        }
        QProcess probe;
        probe.start(python, {"-c", "import coverage"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("coverage is not installed");
        }
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        je::RunPanel runs;
        je::CoveragePanel panel;
        auto* configurations = panel.findChild<QComboBox*>();
        auto* tree = panel.findChild<QTreeView*>();
        QVERIFY(configurations && tree);
        QAbstractItemModelTester modelTest(tree->model(), QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy ready(&panel, &je::CoveragePanel::reportReady);
        QSignalSpy failed(&panel, &je::CoveragePanel::reportFailed);
        QSignalSpy activated(&panel, &je::CoveragePanel::fileActivated);
        auto start = [&](const QString& name) {
            const QString path = dir.filePath(name + ".py");
            writeFile(path, "import time\ntime.sleep(0.5)\nprint(42)\n");
            je::RunConfig config;
            config.name = name;
            panel.run(&runs, config, {python, {path}, dir.path(), QProcessEnvironment::systemEnvironment()}, dir.path());
        };
        start("first");
        start("second");
        QTRY_COMPARE_WITH_TIMEOUT(runs.runningTitles().size(), 2, kTimeoutMs);
        QTRY_COMPARE_WITH_TIMEOUT(ready.size() + failed.size(), 2, kTimeoutMs);
        QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().first().toString()));
        QCOMPARE(configurations->count(), 2);
        const auto check = [&](const QString& name) {
            configurations->setCurrentText(name);
            const QString path = dir.filePath(name + ".py");
            QCOMPARE(panel.marks().size(), 1);
            QCOMPARE(panel.marks().value(je::pathKey(path)).value(2), je::CoverageMark::Covered);
            QCOMPARE(tree->model()->rowCount(), 1);
            const auto index = tree->model()->index(0, 0);
            QCOMPARE(index.data().toString(), name + ".py");
            emit tree->activated(index);
            QCOMPARE(je::pathKey(activated.takeFirst().first().toString()), je::pathKey(path));
        };
        check("first");
        check("second");
        QVERIFY(runs.rerunCurrent());
        QTRY_COMPARE_WITH_TIMEOUT(ready.size() + failed.size(), 3, kTimeoutMs);
        QCOMPARE(ready.size(), 3);
        QCOMPARE(configurations->count(), 2);
        start("discard");
        QTRY_VERIFY_WITH_TIMEOUT(!runs.runningTitles().isEmpty(), kTimeoutMs);
        panel.clear();
        QTRY_VERIFY_WITH_TIMEOUT(!runs.isRunning(), kTimeoutMs);
        QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
        QCOMPARE(configurations->count(), 0);
        QVERIFY(panel.marks().isEmpty());
        QCOMPARE(ready.size(), 3);
        QVERIFY(failed.isEmpty());
    }

    void launchFailureDoesNotAdvertiseRunning() {
        QTemporaryDir dir;
        je::RunConsole console;
        QSignalSpy changes(&console, &je::RunConsole::runningChanged);
        je::RunCommand command;
        command.program = dir.filePath("missing-interpreter.exe");
        command.workingDirectory = dir.path();
        command.environment = QProcessEnvironment::systemEnvironment();
        console.run(command);
        QTRY_VERIFY(!console.isRunning() && !changes.isEmpty());
        QCOMPARE(changes.last().first().toBool(), false);
        je::TestsPanel tests;
        QSignalSpy states(&tests, &je::TestsPanel::runningChanged);
        tests.run("missing", command);
        QTRY_VERIFY(!tests.isRunning() && !states.isEmpty());
        QCOMPARE(states.last().first().toBool(), false);
    }

    void twoRunsStayIndependentOnRapidRerun() {
        QTemporaryDir dir;
        je::RunConsole first;
        je::RunConsole second;
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("Test interpreter unavailable");
        }
        je::RunCommand command;
        command.program = python;
        command.workingDirectory = dir.path();
        command.environment = QProcessEnvironment::systemEnvironment();
        command.arguments = {"-I", "-c", "import time;time.sleep(30)"};
        first.run(command);
        second.run(command);
        QVERIFY(first.isRunning() && second.isRunning());
        QSignalSpy changes(&first, &je::RunConsole::runningChanged);
        command.arguments = {"-I", "-c", "print('replacement finished')"};
        first.run(command);
        QTRY_VERIFY_WITH_TIMEOUT(!first.isRunning(), kTimeoutMs);
        QVERIFY(second.isRunning());
        QCOMPARE(changes.last().first().toBool(), false);
        second.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!second.isRunning(), kTimeoutMs);
    }

    void runOutputSurvivesFloodsWithoutAnUnlimitedSingleLine() {
        QTemporaryDir dir;
        je::RunCommand command;
        command.program = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QVERIFY(QFileInfo::exists(command.program));
        command.workingDirectory = dir.path();
        command.environment = QProcessEnvironment::systemEnvironment();
        command.arguments = {"-I", "-c", "print('x' * 720000);print('10%\\r100%');print('\\x1b[31mfinal\\x1b[0m')"};
        je::RunConsole console;
        auto* output = console.findChild<QPlainTextEdit*>();
        console.run(command);
        QTRY_VERIFY_WITH_TIMEOUT(!console.isRunning(), kTimeoutMs);
        const QString text = output->toPlainText();
        QVERIFY(text.contains("100%\nfinal\n"));
        QVERIFY(!text.contains(QChar(0x1b)));
        QVERIFY(text.size() < 600000);
    }

    void runHandlesSplitUtf8AndInputWhileAnotherConsoleIsBusy() {
        QTemporaryDir dir;
        je::RunCommand command;
        command.program = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QVERIFY(QFileInfo::exists(command.program));
        command.workingDirectory = dir.path();
        command.environment = QProcessEnvironment::systemEnvironment();
        command.arguments = {"-I", "-c", "import os,time; os.write(1, b'\\xe9'); time.sleep(.05); "
                                          "os.write(1, b'\\x9b\\xaa\\n');print('read:',input())"};
        je::RunConsole console;
        je::RunConsole other;
        console.run(command);
        other.run(command);
        auto* output = console.findChild<QPlainTextEdit*>();
        QTRY_VERIFY_WITH_TIMEOUT(output->toPlainText().contains("雪"), kTimeoutMs);
        auto* line = console.findChild<QLineEdit*>();
        line->setText("active");
        emit line->returnPressed();
        QTRY_VERIFY_WITH_TIMEOUT(!console.isRunning(), kTimeoutMs);
        QVERIFY(output->toPlainText().contains("read: active"));
        QVERIFY(other.isRunning());
        other.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!other.isRunning(), kTimeoutMs);
    }

    void twoTestConfigurationsCanBeStoppedIndependently() {
        QTemporaryDir dir;
        je::RunCommand command;
        command.program = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QVERIFY(QFileInfo::exists(command.program));
        command.workingDirectory = dir.path();
        command.environment = QProcessEnvironment::systemEnvironment();
        command.arguments = {"-I", "-c", "import time; time.sleep(30)"};
        je::TestsPanel panel;
        panel.run("first", command);
        panel.run("second", command);
        panel.run("first", command);
        QCOMPARE(panel.runningTitles(), (QStringList{"first", "second"}));
        panel.stopTitled("first");
        QTRY_COMPARE_WITH_TIMEOUT(panel.runningTitles(), QStringList{"second"}, kTimeoutMs);
        panel.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
    }

    void largeTestTreeYieldsBetweenBatches() {
        QTemporaryDir dir;
        je::RunCommand command;
        command.program = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QVERIFY(QFileInfo::exists(command.program));
        command.workingDirectory = dir.path();
        command.environment = QProcessEnvironment::systemEnvironment();
        command.arguments = {"-I", "-c", "import pathlib,sys\n"
                                          "p=next(a.split('=',1)[1] for a in sys.argv if a.startswith('--junitxml='))\n"
                                          "pathlib.Path(p).write_text('<testsuite>'+''.join("
                                          "'<testcase file=\"test.py\" name=\"test_%d\"/>'%i for i in range(4000))"
                                          "+'</testsuite>')"};
        je::TestsPanel panel;
        auto* tree = panel.findChild<QTreeWidget*>();
        int seenBetween = -1;
        connect(tree->model(), &QAbstractItemModel::rowsInserted, &panel, [&] {
            QTimer::singleShot(0, &panel, [&] { seenBetween = countLeaves(tree->invisibleRootItem()); });
        }, Qt::SingleShotConnection);
        QSignalSpy states(&panel, &je::TestsPanel::runningChanged);
        panel.run("batch", command);
        QTRY_VERIFY_WITH_TIMEOUT(states.size() >= 2, kTimeoutMs);
        QCOMPARE(countLeaves(tree->invisibleRootItem()), 4000);
        QVERIFY(seenBetween > 0 && seenBetween < 4000);
    }

    void rerunTargetsCanExceedTheWindowsCommandLineLimit() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest is not installed for the test interpreter");
        }
        QTemporaryDir root;
        QVERIFY(root.isValid());
        writeFile(root.filePath("pytest.ini"), "[pytest]\n");
        writeFile(root.filePath("test_long.py"),
                  "import pytest\n"
                  "@pytest.mark.parametrize('v', range(180), ids=lambda n: 'index-' + str(n) + 'x'*200)\n"
                  "def test_long(v):\n    assert v == 179\n");
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_long.py";
        config.parameters = "--tb=no -q";
        je::TestsPanel panel;
        QSignalSpy running(&panel, &je::TestsPanel::runningChanged);
        panel.run("many", je::buildRunCommand(config, root.path(), python, QProcessEnvironment::systemEnvironment()));
        auto* tree = panel.findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(running.size(), 2, kTimeoutMs);
        QCOMPARE(countLeaves(tree->invisibleRootItem()), 180);
        auto* rerun = panel.findChild<QToolButton*>("rerunFailed");
        QVERIFY(rerun->isEnabled());
        rerun->click();
        QTRY_COMPARE_WITH_TIMEOUT(running.size(), 4, kTimeoutMs);
        QCOMPARE(countLeaves(tree->invisibleRootItem()), 179);
        QVERIFY(rerun->isEnabled());
    }

    void previousProjectCannotDraftEvenAfterRerunningItsTab() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest is not installed for the test interpreter");
        }
        QTemporaryDir root;
        QVERIFY(root.isValid());
        writeFile(root.filePath("test_old.py"), "def test_one(): assert False\n");
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_old.py";
        const auto command = je::buildRunCommand(config, root.path(), python, QProcessEnvironment::systemEnvironment());
        je::TestsPanel panel;
        panel.run("suite", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        const auto source = panel.session(0);
        QVERIFY(source && panel.canHandoff(source->id));
        panel.setHandoff(1, source->id, {source->cases.first().nodeId});
        const int pending = panel.announce("pending");
        panel.resetHandoffProject();
        QVERIFY(!panel.canHandoff(source->id));
        QVERIFY(!panel.findChild<QToolButton*>("rerunHandoff")->isEnabled());
        panel.run("pending", command, pending);
        QVERIFY(!panel.isRunning());
        panel.rerun();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        const auto previous = panel.session(0);
        QVERIFY(previous && previous->id > pending && !previous->currentProject);
        QVERIFY(!panel.canHandoff(previous->id));
        QVERIFY(!panel.findChild<QToolButton*>("draftFailures")->isEnabled());
        panel.run("suite", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        const auto fresh = panel.session(0);
        QVERIFY(fresh && fresh->currentProject && panel.canHandoff(fresh->id));
    }

    void changedAssertionsAndFixtureErrorsStayVisible() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode()) {
            QSKIP("pytest is not installed");
        }
        QTemporaryDir root;
        const QString id = "test_calc.py::test_cap";
        const QString file = root.filePath("test_calc.py");
        writeFile(root.filePath("conftest.py"), "import pytest\n@pytest.fixture\ndef amount(): raise ValueError()\n");
        writeFile(file, "def test_cap(): assert 120 == 100\ndef test_setup(amount): assert amount\n");
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_calc.py";
        je::TestsPanel panel;
        panel.run("refund", je::buildRunCommand(config, root.path(), python, QProcessEnvironment::systemEnvironment()));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        auto* only = panel.findChild<QCheckBox*>("testErrorsOnly");
        QVERIFY(only);
        only->click();
        auto* results = panel.findChild<QTreeWidget*>();
        QVERIFY(results);
        QTRY_VERIFY_WITH_TIMEOUT(results->topLevelItemCount() == 1 && results->topLevelItem(0)->childCount() == 1, kTimeoutMs);
        QCOMPARE(countLeaves(results->invisibleRootItem()), 1);
        QVERIFY(results->topLevelItem(0)->child(0)->text(0).contains("test_setup"));
        panel.setHandoff(1, panel.session(0)->id, {id, "test_calc.py::test_setup"});
        const auto old = panel.handoffObservation(1, id);
        QVERIFY(old && old->outcome == "failed" && !old->testDigest.isEmpty() && !old->configDigest.isEmpty());
        writeFile(root.filePath("conftest.py"), "import pytest\n@pytest.fixture\ndef amount(): return 120\n");
        writeFile(file, "def test_cap(): assert 120 == 1200 // 10\ndef test_setup(amount): assert amount\n");
        panel.findChild<QToolButton*>("rerunHandoff")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        panel.findChild<QToolButton*>("handoffCases")->click();
        auto* list = panel.findChild<QTreeWidget*>("handoffCaseList");
        QVERIFY(list);
        QCOMPARE(list->topLevelItemCount(), 2);
        QCOMPARE(list->topLevelItem(0)->text(3), "Conditions changed");
        QCOMPARE(list->topLevelItem(1)->text(3), "Execution recovered");
        const auto latest = panel.handoffObservation(1, id);
        QVERIFY(latest && latest->outcome == "passed" && latest->testDigest != old->testDigest);
        QVERIFY(!panel.handoffGaps(1, "stale", true, true).isEmpty());
        QVERIFY(!panel.knowsExternalTest(id + "[2]"));
        const int session = panel.session(0)->id;
        QVERIFY(panel.reviewExternalTest(id, "external", old));
        QCOMPARE(panel.session(0)->id, session);
        QVERIFY(!panel.handoffVerified(-1, "stale"));
    }

    void coverageOnlyCreditsTheRequestedCase() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import coverage, pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode()) {
            QSKIP("coverage and pytest are required");
        }
        QTemporaryDir root;
        writeFile(root.filePath("test_cap.py"), "def test_low(): assert True\ndef test_high(): assert False\n");
        je::RunConfig config;
        config.name = "refund";
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_cap.py";
        const auto command = je::buildRunCommand(config, root.path(), python, QProcessEnvironment::systemEnvironment());
        je::TestsPanel tests;
        tests.run(config.name, command);
        QTRY_VERIFY_WITH_TIMEOUT(!tests.isRunning(), kTimeoutMs);
        const auto session = tests.session(0);
        QVERIFY(session && session->cases.size() == 2);
        const QString id = "test_cap.py::test_low";
        tests.setHandoff(1, session->id, {id});
        const auto local = tests.handoffObservation(1, id);
        QVERIFY(local && !local->configDigest.isEmpty());
        je::RunPanel runs;
        je::CoveragePanel coverage;
        QSignalSpy ready(&coverage, &je::CoveragePanel::reportReady);
        QSignalSpy failed(&coverage, &je::CoveragePanel::reportFailed);
        const je::CaseCoverage request{1, id, "tree", local->configDigest};
        coverage.run(&runs, config, command, root.path(), {}, request);
        QTRY_VERIFY_WITH_TIMEOUT(!ready.isEmpty() || !failed.isEmpty(), kTimeoutMs);
        QVERIFY2(failed.isEmpty(), failed.isEmpty() ? "" : qPrintable(failed.first().first().toString()));
        QVERIFY(coverage.caseReport(request));
        QVERIFY(!coverage.caseReport({2, id, "tree", local->configDigest}));
        QVERIFY(!coverage.caseReport({1, "test_cap.py::test_high", "tree", local->configDigest}));
    }

    void handoffPinsOneParameterAcrossRuns() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest is not installed for the test interpreter");
        }
        QTemporaryDir root;
        QVERIFY(root.isValid());
        writeFile(root.filePath("pytest.ini"), "[pytest]\n");
        const auto file = root.filePath("test_example.py");
        writeFile(file, "import pytest\n@pytest.mark.parametrize('v', [1, 2])\ndef test_value(v): assert False\n");
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_example.py";
        const auto command = je::buildRunCommand(config, root.path(), python, QProcessEnvironment::systemEnvironment());
        je::TestsPanel panel;
        panel.run("suite", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        const auto source = panel.session(0);
        QVERIFY(source && !source->subset && panel.canHandoff(source->id));
        auto* tree = panel.findChild<QTreeWidget*>();
        QCOMPARE(countLeaves(tree->invisibleRootItem()), 2);
        tree->topLevelItem(0)->child(0)->setSelected(true);
        QStringList ids;
        connect(&panel, &je::TestsPanel::draftRequested, this, [&](int id, const QList<je::TestCaseResult>& failures) {
            QCOMPARE(id, source->id);
            for (const auto& result : failures) {
                ids.append(result.nodeId);
            }
        });
        panel.findChild<QToolButton*>("draftFailures")->click();
        QCOMPARE(ids, QStringList{"test_example.py::test_value[1]"});
        panel.setHandoff(1, source->id, ids);
        QVERIFY(panel.handoffSummary(1).isEmpty());
        writeFile(file, "import pytest\n@pytest.mark.parametrize('v', [1, 2])\ndef test_value(v): assert v == 1\n");
        panel.run("suite", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QVERIFY(!panel.canHandoff(source->id));
        auto* rerun = panel.findChild<QToolButton*>("rerunHandoff");
        QVERIFY(rerun && rerun->isEnabled());
        rerun->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        const auto targeted = panel.session(0);
        QVERIFY(targeted && targeted->subset);
        QCOMPARE(targeted->cases.size(), 1);
        QCOMPARE(targeted->cases.first().nodeId, ids.first());
        QVERIFY2(panel.handoffSummary(1).contains("1/1"), qPrintable(panel.handoffSummary(1)));
        QVERIFY(panel.findChild<QLabel*>("handoffStatus")->text().contains("1 failed"));
        writeFile(file, "def test_renamed(): pass\n");
        rerun->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QVERIFY(panel.handoffSummary(1).contains("not found"));
        QVERIFY(panel.handoffFailures(1).isEmpty());
        panel.run("suite", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        panel.findChild<QToolButton*>("handoffCases")->click();
        auto* candidates = panel.findChild<QComboBox*>("handoffReplacements");
        QVERIFY(candidates);
        QCOMPARE(candidates->currentIndex(), -1);
        QCOMPARE(candidates->itemText(0), "test_example.py::test_renamed");
        candidates->setCurrentIndex(0);
        QCOMPARE(panel.handoffRevision(1), 1);
        QSignalSpy replacements(&panel, &je::TestsPanel::handoffTargetReplaced);
        panel.findChild<QPushButton*>("confirmReplacement")->click();
        QCOMPARE(replacements.size(), 1);
        QCOMPARE(replacements.first().at(0).toInt(), 1);
        QCOMPARE(replacements.first().at(1).toString(), ids.first());
        QCOMPARE(replacements.first().at(2).toString(), "test_example.py::test_renamed");
        QCOMPARE(panel.handoffRevision(1), 2);
        QCOMPARE(panel.handoffTargets(1), QStringList{"test_example.py::test_renamed"});
        QVERIFY(panel.handoffSummary(1).isEmpty());
        QCOMPARE(panel.findChild<QTreeWidget*>("handoffCaseList")->topLevelItemCount(), 2);
        auto* tabs = panel.findChild<QTabWidget*>();
        emit tabs->tabCloseRequested(tabs->currentIndex());
        QVERIFY(!rerun->isEnabled());
        QVERIFY(panel.handoffSummary(1).isEmpty());
    }

    void targetedResultsFollowTheirHandoff() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest is not installed for the test interpreter");
        }
        QTemporaryDir root;
        const auto file = root.filePath("test_both.py");
        writeFile(file, "def test_a(): assert False\ndef test_b(): assert False\n");
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_both.py";
        je::TestsPanel panel;
        panel.run("suite", je::buildRunCommand(config, root.path(), python, QProcessEnvironment::systemEnvironment()));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        const auto source = panel.session(0);
        QVERIFY(source && panel.canHandoff(source->id));
        const QString a = "test_both.py::test_a";
        const QString b = "test_both.py::test_b";
        panel.setHandoff(1, source->id, {a, b});
        panel.setHandoff(2, source->id, {a});
        auto* rerun = panel.findChild<QToolButton*>("rerunHandoff");
        writeFile(file, "def test_a(): pass\ndef test_b(): assert False\n");
        panel.selectHandoff(1);
        rerun->click();
        panel.selectHandoff(2);
        QVERIFY(!rerun->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QCOMPARE(panel.handoffFailures(1).size(), 1);
        QCOMPARE(panel.handoffFailures(1).first().nodeId, b);
        QVERIFY(panel.handoffFailures(1).first().details.isEmpty());
        QVERIFY(panel.handoffSummary(2).isEmpty());
        rerun->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QVERIFY(panel.handoffSummary(2).contains("1/1"));
        QVERIFY(panel.handoffSummary(1).contains("1 failed"));
        panel.selectHandoff(1);
        panel.findChild<QToolButton*>("handoffCases")->click();
        auto* cases = panel.findChild<QTreeWidget*>("handoffCaseList");
        QVERIFY(cases);
        QCOMPARE(cases->topLevelItemCount(), 2);
        QCOMPARE(cases->topLevelItem(0)->text(0), a);
        QCOMPARE(cases->topLevelItem(1)->text(0), b);
        QCOMPARE(cases->topLevelItem(0)->checkState(0), Qt::Unchecked);
        QCOMPARE(cases->topLevelItem(1)->checkState(0), Qt::Checked);
        cases->setCurrentItem(cases->topLevelItem(1));
        QStringList debug;
        connect(&panel, &je::TestsPanel::debugRequested, this, [&](const je::RunCommand& cmd) { debug = cmd.arguments; });
        panel.findChild<QPushButton*>("debugHandoff")->click();
        QVERIFY(!debug.isEmpty() && debug.last().endsWith(b));
        panel.findChild<QPushButton*>("rerunChecked")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QCOMPARE(panel.session(0)->cases.size(), 1);
        QVERIFY(panel.handoffSummary(1).contains("1 of 2"));
        QVERIFY(!panel.handoffVerified(1, "unknown"));
        panel.setHandoff(3, 0, {});
        QVERIFY(!rerun->isEnabled());
        panel.inheritHandoff(4, 1, {a, b});
        panel.forgetHandoff(1);
        QVERIFY(panel.handoffSummary(1).isEmpty());
        rerun->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QCOMPARE(panel.session(0)->cases.size(), 1);
        QCOMPARE(panel.session(0)->cases.first().nodeId, b);
        panel.selectHandoff(2);
        rerun->click();
        panel.forgetHandoff(2);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QVERIFY(panel.handoffSummary(2).isEmpty());
        panel.resetHandoffProject();
        QVERIFY(panel.handoffSummary(4).isEmpty());
    }

    void integrationRequiresLocalConfirmationAndKeepsBothSources() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest is not installed for the test interpreter");
        }
        QTemporaryDir root;
        const QString id = "test_merge.py::test_value[2]";
        writeFile(root.filePath("test_merge.py"),
                  "import pytest\n@pytest.mark.parametrize('v',[1,2])\ndef test_value(v): assert v == 1\n");
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_merge.py";
        je::TestsPanel panel;
        panel.setIntegrationContext([&] { return root.path(); }, [] { return QString("merge"); }, [] { return QString(); });
        panel.run("C", je::buildRunCommand(config, root.path(), python, QProcessEnvironment::systemEnvironment()));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        const auto original = panel.session(0)->id;
        auto* paste = panel.findChild<QToolButton*>("integrationTests");
        QVERIFY(paste);
        QApplication::clipboard()->setText(je::encodeTestList({"A", "v1", {"test_merge.py::test_value[3]"}}));
        paste->click();
        auto* invalid = panel.findChild<QPushButton*>("importTests");
        QVERIFY(invalid && !invalid->isEnabled());
        invalid->window()->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(panel.session(0)->id, original);
        for (const auto* source : {"A", "B"}) {
            QApplication::clipboard()->setText(je::encodeTestList({source, "v1", {id}}));
            paste->click();
            auto* add = panel.findChild<QPushButton*>("importTests");
            QVERIFY(add && add->isEnabled());
            add->click();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QCOMPARE(panel.session(0)->id, original);
        }
        auto* cases = panel.findChild<QTreeWidget*>("handoffCaseList");
        QVERIFY(cases);
        QCOMPARE(cases->topLevelItemCount(), 1);
        const auto* item = cases->topLevelItem(0);
        QCOMPARE(item->text(0), id);
        QVERIFY(item->text(4).contains("A") && item->text(4).contains("B"));
        panel.findChild<QToolButton*>("rerunHandoff")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QCOMPARE(panel.session(0)->cases.size(), 1);
        QCOMPARE(panel.session(0)->cases.first().nodeId, id);
        QCOMPARE(panel.session(0)->cases.first().outcome, je::TestCaseResult::Outcome::Failed);
    }

    void onlyAnExplicitGroupRunCanVerifyARequiredEnvironment() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() || QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("requires pytest and git");
        }
        QTemporaryDir root, storage;
        je::CheckpointQueue queue(storage.path());
        queue.setProject(root.path());
        je::TestsPanel panel;
        panel.setHandoffChecks(&queue, [] { return false; });
        writeFile(root.filePath(".gitignore"), "__pycache__/\n.pytest_cache/\n");
        writeFile(root.filePath("test_env.py"), "def test_e(): pass\n");
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_env.py";
        const QString id = "test_env.py::test_e";
        auto command = je::buildRunCommand(config, root.path(), python, QProcessEnvironment::systemEnvironment());
        panel.run("first", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        panel.setHandoff(1, panel.session(0)->id, {id});
        panel.findChild<QToolButton*>("rerunHandoff")->click();
        QTRY_VERIFY_WITH_TIMEOUT(panel.handoffSummary(1).contains("Samples match"), kTimeoutMs);
        const auto tree = panel.handoffObservation(1, id)->tree;
        QVERIFY(panel.handoffVerified(1, tree));
        panel.run("second", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        const auto second = panel.session(0)->id;
        QVERIFY(panel.setTestEnvironment(1, id, second, false));
        QVERIFY(panel.handoffVerified(1, tree));
        QVERIFY(panel.setTestEnvironment(1, id, second, true));
        QVERIFY(!panel.handoffVerified(1, tree));
        QVERIFY(panel.rerunReply(second, id) > second);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QVERIFY(!panel.handoffVerified(1, tree));
        panel.planReruns({1});
        auto* list = panel.findChild<QTreeWidget*>("rerunPlan");
        QCOMPARE(list->topLevelItemCount(), 2);
        const auto matches = list->findItems("second", Qt::MatchExactly, 1);
        QCOMPARE(matches.size(), 1);
        list->setCurrentItem(matches.first());
        panel.findChild<QPushButton*>("runGroup")->click();
        QTRY_VERIFY_WITH_TIMEOUT(panel.handoffVerified(1, tree), kTimeoutMs);
        command.environment.insert("MODE", "changed");
        panel.run("second", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QVERIFY(!panel.handoffVerified(1, tree));
        command.environment.remove("MODE");
        panel.run("second", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QVERIFY(!panel.handoffVerified(1, tree));
    }

    void planKeepsEnvironmentsSeparateAndRequiresAFullVerification() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() || QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("requires pytest and git");
        }
        QTemporaryDir root, storage;
        je::CheckpointQueue queue(storage.path());
        queue.setProject(root.path());
        je::TestsPanel panel;
        panel.setHandoffChecks(&queue, [] { return false; });
        writeFile(root.filePath(".gitignore"), "__pycache__/\n.pytest_cache/\n");
        writeFile(root.filePath("test_env.py"),
                  "import os, pytest\n@pytest.mark.parametrize('v',[1,2])\ndef test_e(v):\n"
                  "    if os.getenv('SHOULD_SKIP'): pytest.skip()\n");
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_env.py";
        auto command = je::buildRunCommand(config, root.path(), python, QProcessEnvironment::systemEnvironment());
        panel.run("first", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        const auto first = panel.session(0)->id;
        const QString a = "test_env.py::test_e[1]";
        const QString b = "test_env.py::test_e[2]";
        panel.setHandoff(1, first, {a, b});
        panel.setHandoff(2, first, {a});
        panel.setHandoff(3, first, {a});
        command.environment.insert("SHOULD_SKIP", "secret-value");
        panel.run("second", command);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        const auto second = panel.session(0)->id;
        QCOMPARE(panel.replyReports(a).size(), 2);
        QVERIFY(panel.replyReports("test_env.py::test_e").isEmpty());
        QVERIFY(panel.setTestEnvironment(1, a, second, true));
        panel.planReruns({1, 2, 3});
        auto* list = panel.findChild<QTreeWidget*>("rerunPlan");
        QVERIFY(list);
        QCOMPARE(list->topLevelItemCount(), 3);
        QCOMPARE(panel.session(0)->id, second);
        for (int i = 0; i < list->topLevelItemCount(); ++i) {
            const auto* row = list->topLevelItem(i);
            for (int j = 0; j < list->columnCount(); ++j) {
                QVERIFY(!row->text(j).contains("secret-value"));
            }
            if (row->text(0) == a && row->text(1) == "second") {
                list->setCurrentItem(list->topLevelItem(i));
            }
        }
        panel.findChild<QPushButton*>("runGroup")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QVERIFY(panel.handoffSummary(1).isEmpty());
        QCOMPARE(panel.session(0)->cases.first().outcome, je::TestCaseResult::Outcome::Skipped);
        QCOMPARE(panel.rerunReply(second, a), 0);
        panel.selectHandoff(1);
        panel.findChild<QToolButton*>("rerunHandoff")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(panel.handoffObservation(1, a) && !panel.handoffObservation(1, a)->tree.isEmpty(), kTimeoutMs);
        const auto tree = panel.handoffObservation(1, a)->tree;
        QVERIFY(panel.handoffPassed(1, b, tree));
        QVERIFY(!panel.handoffVerified(1, tree));
        QVERIFY(panel.handoffGaps(1, tree, false, false).join(' ').contains("second"));
        panel.resetHandoffProject();
        QVERIFY(panel.replyReports(a).isEmpty());
        QVERIFY(!list->window()->isVisible());
    }

    void handoffSamplesSavedFilesOnlyOnDemand() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (!probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0 || QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("requires pytest and git");
        }
        QTemporaryDir root, storage;
        je::CheckpointQueue queue(storage.path());
        queue.setProject(root.path());
        QSignalSpy recorded(&queue, &je::CheckpointQueue::recorded);
        bool unsaved = false;
        je::TestsPanel panel;
        panel.setHandoffChecks(&queue, [&] { return unsaved; });
        const auto file = root.filePath("test_disk.py");
        writeFile(root.filePath(".gitignore"), "__pycache__/\n.pytest_cache/\n");
        writeFile(file, "def test_disk(): assert False\n");
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "test_disk.py";
        panel.run("suite", je::buildRunCommand(config, root.path(), python, QProcessEnvironment::systemEnvironment()));
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        const auto source = panel.session(0);
        QVERIFY(source && panel.canHandoff(source->id));
        panel.setHandoff(1, source->id, {"test_disk.py::test_disk"});
        const QByteArray passing = "def test_disk(): pass\n";
        writeFile(file, passing);
        auto* rerun = panel.findChild<QToolButton*>("rerunHandoff");
        rerun->click();
        QVERIFY(panel.isRunning());
        QTRY_VERIFY_WITH_TIMEOUT(panel.handoffSummary(1).contains("Samples match"), kTimeoutMs);
        QString sampled;
        bool done = false;
        queue.run(&panel, [&](const je::CheckpointStore& store, const QString&) {
            QString error;
            sampled = je::snapshotTree(store, &error);
        }, [&] { done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, kTimeoutMs);
        QVERIFY(panel.handoffVerified(1, sampled));
        QVERIFY(panel.handoffPassed(1, "test_disk.py::test_disk", sampled));
        QVERIFY(!panel.handoffPassed(1, "test_disk.py::test_other", sampled));
        QVERIFY(panel.handoffGaps(1, sampled, false, false, "test_disk.py::test_disk").isEmpty());
        QVERIFY(!panel.handoffGaps(1, sampled, false, false, "test_disk.py::test_missing").isEmpty());
        QVERIFY(!panel.handoffVerified(1, "another-tree"));
        int checks = 0;
        const auto check = [&] { panel.checkHandoff(1, &panel, [&] { ++checks; }); };
        writeFile(file, passing + "# changed\n");
        check();
        QTRY_COMPARE_WITH_TIMEOUT(checks, 1, kTimeoutMs);
        QVERIFY(panel.handoffSummary(1).contains("Files changed"));
        QVERIFY(panel.handoffSummary(1).contains("1/1"));
        writeFile(file, passing);
        check();
        QTRY_COMPARE_WITH_TIMEOUT(checks, 2, kTimeoutMs);
        QVERIFY(panel.handoffSummary(1).contains("Samples match"));
        unsaved = true;
        check();
        QTRY_COMPARE_WITH_TIMEOUT(checks, 3, kTimeoutMs);
        QVERIFY(panel.handoffSummary(1).contains("Unsaved"));
        unsaved = false;
        writeFile(file, "def test_disk():\n    from pathlib import Path\n    Path('extra.txt').write_text('new')\n");
        rerun->click();
        QTRY_VERIFY_WITH_TIMEOUT(panel.handoffSummary(1).contains("Files changed"), kTimeoutMs);
        writeFile(root.filePath("huge.log"), QByteArray(5 * 1024 * 1024, 'x'));
        rerun->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QVERIFY(panel.handoffSummary(1).contains("Unable to verify"));
        QVERIFY(panel.handoffSummary(1).contains("1/1"));
        rerun->click();
        panel.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isRunning(), kTimeoutMs);
        QVERIFY(panel.handoffSummary(1).contains("cancelled"));
        QTRY_VERIFY_WITH_TIMEOUT(!queue.findChild<QFutureWatcherBase*>(), kTimeoutMs);
        QVERIFY(panel.handoffFailures(1).isEmpty());
        QCOMPARE(recorded.size(), 0);
    }

    void pytestResultsFillTheTreeAndFailuresRerun_data() {
        QTest::addColumn<QString>("folder");
        QTest::newRow("project root") << QStringLiteral(".");
        QTest::newRow("nested root") << QStringLiteral("工具 child");
    }

    void pytestResultsFillTheTreeAndFailuresRerun() {
        QFETCH(QString, folder);
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QProcess probe;
        probe.start(python, {"-c", "import pytest"});
        if (python.isEmpty() || !probe.waitForFinished(kTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("pytest is not installed for the test interpreter");
        }
        QTemporaryDir root;
        QVERIFY(root.isValid());
        writeFile(root.filePath("pytest.ini"), "[pytest]\n");
        const QDir project(QDir::cleanPath(root.filePath(folder)));
        QVERIFY(project.mkpath("tests"));
        writeFile(project.filePath("tests/test_sample.py"),
                  "def test_ok():\n    assert True\n\n\nclass TestGroup:\n    def test_bad(self):\n"
                  "        assert 1 == 2\n\n    def test_inside(self):\n        assert 'a' in 'abc'\n");
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Pytest;
        config.target = "tests";
        const je::RunCommand command = je::buildRunCommand(config, project.path(), python, QProcessEnvironment::systemEnvironment());
        je::TestsPanel panel;
        QSignalSpy running(&panel, &je::TestsPanel::runningChanged);
        QSignalSpy locations(&panel, &je::TestsPanel::locationActivated);
        panel.run("tests", command);
        QVERIFY(QTest::qWaitFor([&] { return running.size() >= 2; }, kTimeoutMs));
        auto* tree = panel.findChild<QTreeWidget*>();
        QCOMPARE(tree->topLevelItemCount(), 1);
        QCOMPARE(countLeaves(tree->topLevelItem(0)), 3);
        emit tree->itemDoubleClicked(tree->topLevelItem(0), 0);
        QCOMPARE(locations.count(), 1);
        QCOMPARE(locations.first().first().toString(), project.filePath("tests/test_sample.py"));
        const QList<QLabel*> labels = panel.findChildren<QLabel*>();
        const bool summarised = std::any_of(labels.cbegin(), labels.cend(),
                                            [](QLabel* label) { return label->text().startsWith("2 passed, 1 failed"); });
        QVERIFY(summarised);
        // 只重跑失敗的那一個 / Only the failing one runs again.
        auto* rerun = panel.findChild<QToolButton*>("rerunFailed");
        QVERIFY(rerun);
        QVERIFY(rerun->isEnabled());
        rerun->click();
        QVERIFY(QTest::qWaitFor([&] { return running.size() >= 4; }, kTimeoutMs));
        QCOMPARE(tree->topLevelItemCount(), 1);
        auto* file = tree->topLevelItem(0);
        QCOMPARE(countLeaves(file), 1);
        QCOMPARE(file->childCount(), 1);
        auto* group = file->child(0);
        QCOMPARE(group->text(0), QStringLiteral("TestGroup"));
        QCOMPARE(group->childCount(), 1);
        emit tree->itemDoubleClicked(group->child(0), 0);
        QCOMPARE(locations.count(), 2);
        QCOMPARE(locations.last().first().toString(), project.filePath("tests/test_sample.py"));
        QCOMPARE(locations.last().at(1).toInt(), 6);
    }

    void blameHistoryAndStashUseRealGit() {
        if (QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("git is not on PATH");
        }
        QTemporaryDir repo;
        QVERIFY(git(repo.path(), {"init", "-q"}));
        QVERIFY(git(repo.path(), {"config", "user.email", "test@example.invalid"}));
        QVERIFY(git(repo.path(), {"config", "user.name", "Tester"}));
        writeFile(repo.filePath("a.py"), "one\ntwo\n");
        QVERIFY(git(repo.path(), {"add", "a.py"}));
        QVERIFY(git(repo.path(), {"commit", "-q", "-m", "First"}));
        je::GitRepository repository;
        repository.setProjectRoot(repo.path());
        QTRY_VERIFY_WITH_TIMEOUT(!repository.status().headOid.isEmpty(), kTimeoutMs);
        QByteArray blame;
        repository.run({"blame", "--porcelain", "--contents", "-", "--", "a.py"}, je::GitRepository::Lane::Read, this,
                       [&blame](bool ok, const QByteArray& output, const QString&) { blame = ok ? output : QByteArray("failed"); },
                       "one\nchanged\nthree\n");
        QVERIFY(QTest::qWaitFor([&] { return !blame.isEmpty(); }, kTimeoutMs));
        const QList<je::BlameLine> lines = je::parseBlamePorcelain(blame);
        QCOMPARE(lines.size(), 3);
        QCOMPARE(lines[0].author, QString("Tester"));
        QCOMPARE(lines[0].summary, QString("First"));
        QVERIFY(lines[1].uncommitted());
        QByteArray log;
        repository.run({"log", "--date=short", "--format=%H%x00%h%x00%an%x00%ad%x00%s", "--", "a.py"},
                       je::GitRepository::Lane::Read, this, [&log](bool, const QByteArray& output, const QString&) { log = output; });
        QVERIFY(QTest::qWaitFor([&] { return !log.isEmpty(); }, kTimeoutMs));
        QCOMPARE(je::parseGitLog(log).value(0).subject, QString("First"));
        writeFile(repo.filePath("a.py"), "one\ntwo\nmore\n");
        QVERIFY(git(repo.path(), {"stash", "push", "-m", "work in progress"}));
        QByteArray stashes;
        repository.run({"stash", "list", "--format=%gd%x00%s"}, je::GitRepository::Lane::Read, this,
                       [&stashes](bool, const QByteArray& output, const QString&) { stashes = output; });
        QVERIFY(QTest::qWaitFor([&] { return !stashes.isEmpty(); }, kTimeoutMs));
        const QList<je::GitStash> parsed = je::parseStashList(stashes);
        QCOMPARE(parsed.size(), 1);
        QVERIFY(parsed[0].description.contains("work in progress"));
    }
};

QTEST_MAIN(TestToolsIntegration)
#include "test_tools_integration.moc"
