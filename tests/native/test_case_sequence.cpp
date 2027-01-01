#include "core/CaseSequence.h"
#include "core/PytestResults.h"
#include "core/RunConfig.h"

#include <QProcess>
#include <QSaveFile>
#include <QtTest>

namespace {

using Outcome = je::CaseOutcome;
using Stage = je::CaseStage;
using Issue = je::SequenceIssue;

constexpr int kTimeoutMs = 30000;
const QString kCache = QStringLiteral("test_x.py::test_cache");
const QString kRefund = QStringLiteral("test_x.py::test_refund[TWD]");
const QString kOther = QStringLiteral("test_x.py::test_refund[JPY]");

je::CaseSequence sequence(const QStringList& nodes) {
    je::CaseSequence result;
    result.issue = Issue::None;
    QHash<QString, int> occurrences;
    for (const auto& node : nodes) {
        const auto i = static_cast<int>(result.steps.size());
        result.steps.append({node, ++occurrences[node], i, i, i, i, Outcome::Passed, Outcome::Passed, Outcome::Passed});
    }
    return result;
}

bool save(const QString& path, const QByteArray& data) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

void runPytest(const QTemporaryDir& root, je::TestReport& report, const QStringList& targets = {}, bool stop = false) {
    const auto path = root.filePath("run.xml");
    je::RunCommand command;
    command.program = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
#ifdef Q_OS_UNIX
    QTemporaryDir links;
    command.workingDirectory = links.filePath("project");
    QVERIFY(QFile::link(root.path(), command.workingDirectory));
#else
    command.workingDirectory = root.path();
#endif
    command.arguments = {"-m", "pytest", "-q"};
    if (stop) command.arguments.append("-x");
    const auto prepared = je::prepareTestInvocation(command.arguments, targets, path);
    QVERIFY2(prepared.error.isEmpty(), qPrintable(prepared.error));
    QProcess process;
    process.setWorkingDirectory(command.workingDirectory);
    process.setProcessChannelMode(QProcess::MergedChannels);
    const auto began = QDateTime::currentDateTimeUtc();
    process.start(command.program, prepared.arguments);
    QVERIFY2(process.waitForFinished(kTimeoutMs), qPrintable(process.errorString()));
    const auto output = process.readAll();
    QCOMPARE(process.exitStatus(), QProcess::NormalExit);
    QVERIFY2(process.exitCode() == 0 || process.exitCode() == 1, output.constData());
    std::atomic_bool cancel = false;
    report = je::readTestReport(path, cancel, root.path());
    report.conditions = je::readTestConditions(path, command, began, cancel);
    QCOMPARE(report.state, je::TestReport::State::Complete);
}

}  // namespace

class TestCaseSequence : public QObject {
    Q_OBJECT

private slots:
    void equalSetsInTheWrongOrderDoNotProveAPass() {
        auto before = sequence({kCache, kRefund});
        before.steps[1].call = Outcome::Failed;
        auto reversed = sequence({kRefund, kCache});
        reversed.requested = {kCache, kRefund};
        QCOMPARE(reversed.firstMismatch(), 0);
        QVERIFY(reversed.complete());
        QVERIFY(!reversed.reliable());
        const auto diff = je::compareSequences(before, reversed, 1, 0);
        QCOMPARE(diff.firstDivergence, 0);
        QCOMPARE(diff.missing, QList<int>{0});
        QVERIFY(!diff.comparable);
        QCOMPARE(diff.target, Outcome::Unknown);
        const auto solo = je::compareSequences(before, sequence({kRefund}));
        QVERIFY(solo.comparable);
        QCOMPARE(solo.target, Outcome::Passed);
        QCOMPARE(solo.missing, QList<int>{0});
    }

    void addedAndMissingNodesDoNotMakeCommonNodesMove() {
        const auto before = sequence({kCache, kCache, kOther, kRefund});
        const auto after = sequence({kCache, kOther, kRefund});
        const auto diff = je::compareSequences(before, after);
        QCOMPARE(diff.missing, QList<int>{1});
        QVERIFY(diff.added.isEmpty());
        QVERIFY(diff.moved.isEmpty());
        QCOMPARE(diff.firstDivergence, 1);
        const auto changed = je::compareSequences(after, sequence({kOther, kCache, kCache, kRefund}));
        QCOMPARE(changed.moved, QList<int>({0, 1}));
        QCOMPARE(changed.added, QList<int>{2});
        QVERIFY(changed.missing.isEmpty());
        QVERIFY(!je::compareSequences(before, after, 1, 0).comparable);
        QVERIFY(!je::compareSequences(before, sequence({kOther})).comparable);
    }

    void firstChangedStageIncludesThePrerequisite() {
        const auto before = sequence({kCache, kRefund});
        auto after = before;
        after.steps[1].call = Outcome::Failed;
        auto diff = je::compareSequences(before, after);
        QCOMPARE(diff.firstDivergence, 1);
        QCOMPARE(diff.stage, Stage::Call);
        QCOMPARE(diff.target, Outcome::Failed);
        after.steps[0].teardown = Outcome::Failed;
        diff = je::compareSequences(before, after);
        QCOMPARE(diff.firstDivergence, 0);
        QCOMPARE(diff.stage, Stage::Teardown);
        after.steps[0].setup = Outcome::Failed;
        after.steps[0].call = Outcome::Unknown;
        QCOMPARE(je::compareSequences(before, after).stage, Stage::Setup);
        QCOMPARE(je::compareSequences(before, before).firstDivergence, -1);
        after.issue = Issue::Incomplete;
        QVERIFY(!je::compareSequences(before, after).comparable);
        QVERIFY(!je::compareSequences(before, before, -1, 4).comparable);
    }

    void realPytestPreservesRepeatedTargetsAndParameterValues() {
        if (!QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) QSKIP("No test Python");
        QTemporaryDir root;
        QVERIFY(save(root.filePath("pytest.ini"), "[pytest]\n"));
        QVERIFY(save(root.filePath("conftest.py"), "def pytest_collection_modifyitems(items):\n"
                     "    items[:] = [items[0], items[1], items[0]]\n"));
        QVERIFY(save(root.filePath("test_x.py"), "import pytest\n"
                     "@pytest.mark.parametrize('v', ['TWD', 'JPY'])\n"
                     "def test_refund(v): pass\n"));
        je::TestReport report;
        const QStringList targets{kRefund, kOther, kRefund};
        runPytest(root, report, targets);
        QCOMPARE(report.sequence.requested, targets);
        QCOMPARE(report.sequence.actual(), targets);
        QVERIFY(report.sequence.reliable());
        QCOMPARE(report.sequence.steps.at(2).occurrence, 2);
        QCOMPARE(report.sequence.steps.at(2).reportIndex, 2);
        QCOMPARE(report.sequence.steps.at(1).occurrence, 1);
        QVERIFY(!report.conditions.value(kRefund).testDigest.isEmpty());
    }

    void realPytestCanDropRequestedDuplicates() {
        if (!QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) QSKIP("No test Python");
        QTemporaryDir root;
        QVERIFY(save(root.filePath("pytest.ini"), "[pytest]\n"));
        QVERIFY(save(root.filePath("conftest.py"), "def pytest_collection_modifyitems(items):\n"
                     "    items[:] = items[:1]\n"));
        QVERIFY(save(root.filePath("test_x.py"), "def test_cache(): pass\n"));
        je::TestReport report;
        const QStringList requested{kCache, kCache};
        runPytest(root, report, requested);
        QCOMPARE(report.sequence.requested, requested);
        QCOMPARE(report.sequence.actual(), QStringList{kCache});
        QCOMPARE(report.sequence.firstMismatch(), 1);
        QVERIFY(report.sequence.complete());
        QVERIFY(!report.sequence.reliable());
    }

    void projectFiltersAreVisibleEvenWithoutCommandLineSelectors() {
        if (!QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) QSKIP("No test Python");
        QTemporaryDir root;
        QVERIFY(save(root.filePath("pytest.ini"), "[pytest]\naddopts = -k cache\n"));
        QVERIFY(save(root.filePath("test_x.py"), "def test_cache(): pass\ndef test_skipped_by_filter(): assert False\n"));
        je::TestReport report;
        runPytest(root, report);
        QCOMPARE(report.summary.passed, 1);
        QVERIFY(report.sequence.requested.isEmpty());
        QVERIFY(report.sequence.deselected);
        QVERIFY(report.sequence.reliable());
    }

    void realPytestCanReorderAfterCollection() {
        if (!QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) QSKIP("No test Python");
        QTemporaryDir root;
        QVERIFY(save(root.filePath("pytest.ini"), "[pytest]\n"));
        QVERIFY(save(root.filePath("conftest.py"), "def pytest_runtestloop(session):\n    session.items.reverse()\n"));
        QVERIFY(save(root.filePath("test_x.py"), "def test_cache(): pass\ndef test_other(): pass\n"));
        je::TestReport report;
        const QStringList requested{kCache, "test_x.py::test_other"};
        runPytest(root, report, requested);
        QCOMPARE(report.sequence.requested, requested);
        QCOMPARE(report.sequence.actual(), QStringList({requested.last(), kCache}));
        QCOMPARE(report.sequence.steps[0].collected, 1);
        QCOMPARE(report.sequence.steps[0].started, 0);
        QCOMPARE(report.sequence.steps[1].finished, 1);
        QCOMPARE(report.sequence.steps[1].reportIndex, 1);
        QCOMPARE(report.sequence.firstMismatch(), 0);
        QVERIFY(report.sequence.complete());
        QVERIFY(!report.sequence.reliable());
    }

    void realPytestSeparatesSetupCallAndCleanup() {
        if (!QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) QSKIP("No test Python");
        QTemporaryDir root;
        QVERIFY(save(root.filePath("pytest.ini"), "[pytest]\n"));
        QVERIFY(save(root.filePath("test_x.py"), "import pytest\n"
                     "@pytest.fixture\ndef bad_setup(): assert False\n"
                     "@pytest.fixture\ndef bad_cleanup():\n    yield\n    assert False\n"
                     "def test_prepare(bad_setup): pass\n"
                     "def test_check(): assert False\n"
                     "def test_cleanup(bad_cleanup): pass\n"
                     "@pytest.mark.skip\ndef test_ignored(): pass\n"));
        je::TestReport report;
        runPytest(root, report);
        QCOMPARE(report.sequence.issue, Issue::None);
        QCOMPARE(report.sequence.steps.size(), 4);
        const auto& steps = report.sequence.steps;
        QCOMPARE(steps[0].failureStage(), Stage::Setup);
        QCOMPARE(steps[0].call, Outcome::Unknown);
        QCOMPARE(steps[1].failureStage(), Stage::Call);
        QCOMPARE(steps[2].failureStage(), Stage::Teardown);
        QCOMPARE(steps[2].call, Outcome::Passed);
        QVERIFY(!steps[2].passed());
        QCOMPARE(steps[3].setup, Outcome::Skipped);
        QVERIFY(!report.sequence.reliable());
        QVERIFY(report.conditions.value(steps[0].node).fixtures.contains("test_x.py"));
    }

    void realPytestRetainsUnstartedCasesOnEarlyExit() {
        if (!QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) QSKIP("No test Python");
        QTemporaryDir root;
        QVERIFY(save(root.filePath("pytest.ini"), "[pytest]\n"));
        QVERIFY(save(root.filePath("test_x.py"), "def test_cache(): assert False\ndef test_later(): pass\n"));
        je::TestReport report;
        runPytest(root, report, {}, true);
        QCOMPARE(report.summary.failed, 1);
        QCOMPARE(report.sequence.issue, Issue::Incomplete);
        QCOMPARE(report.sequence.issueIndex, 1);
        QCOMPARE(report.sequence.actual(), QStringList{kCache});
        QCOMPARE(report.sequence.steps.size(), 2);
        QCOMPARE(report.sequence.steps[0].reportIndex, 0);
        QCOMPARE(report.sequence.steps[1].collected, 1);
        QCOMPARE(report.sequence.steps[1].started, -1);
        QCOMPARE(report.sequence.steps[1].reportIndex, -1);
    }
};

QTEST_GUILESS_MAIN(TestCaseSequence)
#include "test_case_sequence.moc"
