#include "core/PytestResults.h"
#include "core/RunConfig.h"

#include <QSaveFile>
#include <QtTest>

namespace {

constexpr char kOneCase[] = R"j(<testsuites><testsuite tests="1" errors="0" failures="0" skipped="0">
<testcase classname="test_x" name="test_value" file="test_x.py" line="0"/></testsuite></testsuites>)j";
constexpr char kEvents[] = "pytest/1\t0\ncollect\ttest_x.py::test_value\nstart\t0\nsetup\t0\tpassed\n"
                           "call\t0\tpassed\nteardown\t0\tpassed\nfinish\t0\nend\t0\n";

je::TestReport reportWith(const QByteArray& events, const QByteArray& xml = kOneCase, const QByteArray& targets = {}) {
    QTemporaryDir root;
    const auto path = root.filePath("report.xml");
    const auto write = [&path](const QString& suffix, const QByteArray& bytes) {
        QSaveFile file(path + suffix);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
    };
    if (!write({}, xml) || (!events.isNull() && !write(".root.events", events))
        || (!targets.isNull() && !write(".targets", targets))) {
        return {};
    }
    return je::readTestReport(path, std::atomic_bool{false}, root.path());
}

const char kXml[] = R"j(<?xml version="1.0" encoding="utf-8"?>
<testsuites><testsuite name="pytest" errors="1" failures="1" skipped="1" tests="4" time="0.5">
<testcase classname="tests.test_math" name="test_add" file="tests/test_math.py" line="3" time="0.001"/>
<testcase classname="tests.test_math.TestDivide" name="test_zero[1]" file="tests/test_math.py" line="10" time="0.25">
<failure message="AssertionError: assert 1 == 2">def test_zero():
&gt;       assert 1 == 2
E       AssertionError

tests/test_math.py:12: AssertionError</failure></testcase>
<testcase classname="tests.test_io" name="test_skip" file="tests/test_io.py" line="0" time="0"><skipped message="not on Windows" type="pytest.skip">skip</skipped></testcase>
<testcase classname="tests.test_io" name="test_error" file="tests/test_io.py" line="5" time="0.1"><error message="fixture failed">E boom</error></testcase>
</testsuite></testsuites>)j";

}  // namespace

class TestPytestResults : public QObject {
    Q_OBJECT

private slots:
    void missingFinishNeverInvalidatesTheOrdinaryReport() {
        const auto legacy = reportWith({});
        QCOMPARE(legacy.state, je::TestReport::State::Complete);
        QCOMPARE(legacy.sequence.issue, je::SequenceIssue::NoEvents);
        const auto partial = reportWith(QByteArray(kEvents).replace("finish\t0\n", ""));
        QCOMPARE(partial.state, je::TestReport::State::Complete);
        QCOMPARE(partial.summary.passed, 1);
        QCOMPARE(partial.sequence.issue, je::SequenceIssue::Incomplete);
        QCOMPARE(partial.sequence.issueIndex, 0);
        QCOMPARE(partial.sequence.steps.size(), 1);
        QCOMPARE(partial.sequence.steps.first().finished, -1);
        QCOMPARE(partial.sequence.steps.first().call, je::CaseOutcome::Passed);
    }

    void eventsDistinguishNotEnteredFromASkippedCall() {
        auto xml = QByteArray(kOneCase).replace("skipped=\"0\"", "skipped=\"1\"")
                       .replace("line=\"0\"/>", "line=\"0\"><skipped/></testcase>");
        auto skipped = QByteArray(kEvents).replace("setup\t0\tpassed\ncall\t0\tpassed", "setup\t0\tskipped");
        const auto setup = reportWith(skipped, xml);
        QCOMPARE(setup.sequence.issue, je::SequenceIssue::None);
        QCOMPARE(setup.sequence.steps.first().setup, je::CaseOutcome::Skipped);
        QCOMPARE(setup.sequence.steps.first().call, je::CaseOutcome::Unknown);
        const auto body = reportWith(QByteArray(kEvents).replace("call\t0\tpassed", "call\t0\tskipped"), xml);
        QCOMPARE(body.sequence.issue, je::SequenceIssue::None);
        QCOMPARE(body.sequence.steps.first().call, je::CaseOutcome::Skipped);
        QCOMPARE(body.sequence.steps.first().reportIndex, 0);
    }

    void malformedEventsCannotEstablishAResult() {
        using Issue = je::SequenceIssue;
        const QByteArray events(kEvents);
        const QList<std::pair<QByteArray, Issue>> bad{
            {QByteArray(events).replace("test_value", "test_\xc3\x28"), Issue::Invalid},
            {QByteArray(events).replace("pytest/1", "pytest/2"), Issue::Invalid},
            {QByteArray(events).replace("start\t0", "start\t-0"), Issue::Invalid},
            {QByteArray(events).replace("start\t0", "start\t1"), Issue::Invalid},
            {QByteArray(events).replace("call\t0\tpassed", "call\t0\tunknown"), Issue::Invalid},
            {QByteArray(events).replace("setup\t0\tpassed", "setup\t0\tfailed"), Issue::Invalid},
            {QByteArray(events).replace("setup\t0\tpassed", "setup\t0\tpassed\nsetup\t0\tpassed"), Issue::Retry},
            {QByteArray(events).replace("start\t0", "start\t0\nstart\t0"), Issue::Overlap},
            {QByteArray(events).replace("finish\t0", "finish\t0\nstart\t0"), Issue::Retry},
            {QByteArray(events).replace("teardown\t0\tpassed\n", ""), Issue::Incomplete},
            {QByteArray(events).replace("end\t0", "end\t2"), Issue::Incomplete},
            {QByteArray(events).replace("end\t0", "end\t1"), Issue::ReportMismatch},
            {QByteArray(events).replace("end\t0\n", ""), Issue::Incomplete},
            {events + "end\t0\n", Issue::Invalid},
            {"pytest/1\t0\nparallel\n", Issue::Parallel},
            {"pytest/1\t0\nretry\n", Issue::Retry},
            {"pytest/1\t0\ntoo-many\n", Issue::TooManySteps},
            {"pytest/1\t0\ntoo-large\n", Issue::TooLarge},
        };
        for (const auto& [input, issue] : bad) {
            const auto report = reportWith(input);
            QCOMPARE(report.state, je::TestReport::State::Complete);
            QCOMPARE(report.sequence.issue, issue);
            QVERIFY(!report.sequence.reliable());
            QVERIFY(!je::sequenceIssueText(issue).isEmpty());
        }
    }

    void aPartialOrConflictingJUnitReportNeverConfirmsAnOrder() {
        const auto original = reportWith(kEvents);
        QVERIFY(original.sequence.reliable());
        const QList<QByteArray> conflicts{
            QByteArray(kOneCase).replace("tests=\"1\"", "tests=\"2\""),
            QByteArray(kOneCase).replace("test_value", "test_other"),
            QByteArray(kOneCase).replace("<testcase ", "</testsuite><testcase ").replace("</testsuite></testsuites>", "</testsuites>"),
            QByteArray(kOneCase).replace("line=\"0\"/>", "line=\"0\"><failure/></testcase>"),
            QByteArray(kOneCase).replace("line=\"0\"/>", "line=\"0\"><unknown/></testcase>"),
            QByteArray(kOneCase).chopped(3)
        };
        for (const auto& xml : conflicts) {
            const auto report = reportWith(kEvents, xml);
            QCOMPARE(report.sequence.issue, je::SequenceIssue::ReportMismatch);
            QCOMPARE(report.sequence.actual(), QStringList{"test_x.py::test_value"});
            QVERIFY(!report.sequence.reliable());
        }
    }

    void targetsAreReadOnlyForTheRunThatRequestedThem() {
        const auto targeted = QByteArray(kEvents).replace("pytest/1\t0", "pytest/1\t1");
        const auto unrelated = reportWith(kEvents, kOneCase, "test_x.py::other");
        QVERIFY(unrelated.sequence.requested.isEmpty());
        QVERIFY(unrelated.sequence.reliable());
        const auto missing = reportWith(targeted);
        QCOMPARE(missing.sequence.issue, je::SequenceIssue::Incomplete);
        QCOMPARE(missing.sequence.actual(), QStringList{"test_x.py::test_value"});
        const auto invalid = reportWith(targeted, kOneCase, "test_x.py::\xf0\x9f");
        QCOMPARE(invalid.sequence.issue, je::SequenceIssue::Invalid);
        const auto same = reportWith(targeted, kOneCase, "test_x.py::test_value");
        QVERIFY(same.sequence.reliable());
        const auto other = reportWith(targeted, kOneCase, "test_x.py::test_other");
        QCOMPARE(other.sequence.firstMismatch(), 0);
        QVERIFY(other.sequence.complete());
        QVERIFY(!other.sequence.reliable());
    }

    void remoteAndCancelledReportsNeverPublishLocalEvents() {
        QTemporaryDir root;
        const auto path = root.filePath("remote.xml");
        for (const auto& suffix : {QString(), QStringLiteral(".root.events")}) {
            QSaveFile file(path + suffix);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.write(suffix.isEmpty() ? kOneCase : kEvents) > 0);
            QVERIFY(file.commit());
        }
        std::atomic_bool cancel = false;
        const auto remote = je::readTestReport(path, cancel, root.path(), [](const QString& file) { return file; });
        QCOMPARE(remote.summary.passed, 1);
        QCOMPARE(remote.sequence.issue, je::SequenceIssue::NoEvents);
        cancel = true;
        const auto cancelled = je::readTestReport(path, cancel, root.path());
        QCOMPARE(cancelled.state, je::TestReport::State::Cancelled);
        QVERIFY(cancelled.sequence.steps.isEmpty());
    }

    void eventBoundsDoNotLimitOrdinaryReports() {
        const auto huge = reportWith(QByteArray(je::CaseSequence::kMaxBytes + 1, 'x'));
        QCOMPARE(huge.sequence.issue, je::SequenceIssue::TooLarge);
        QCOMPARE(huge.summary.passed, 1);
        const auto many = reportWith("pytest/1\t0\n" + QByteArray("collect\ttest_x.py::test_value\n")
                                                        .repeated(je::CaseSequence::kMaxSteps + 1));
        QCOMPARE(many.sequence.issue, je::SequenceIssue::TooManySteps);
        QCOMPARE(many.sequence.steps.size(), je::CaseSequence::kMaxSteps);
        QCOMPARE(many.summary.passed, 1);
        QVERIFY(!many.sequence.reliable());
    }

    void pythonVersionNeverIncludesEnvironmentOrBuildDetails() {
        QTemporaryDir root;
        je::RunCommand command;
        command.workingDirectory = root.path();
        command.environment.insert("EXAMPLE", "private");
        const auto path = root.filePath("out.xml");
        QFile report(path + ".root.cases");
        QVERIFY(report.open(QIODevice::WriteOnly));
        report.write(R"j([["python","3.12.3 (private)","pytest","prefix"],"",{"case.py::test_a":[]}])j");
        report.close();
        std::atomic_bool cancel = false;
        const auto samples = je::readTestConditions(path, command, QDateTime::currentDateTimeUtc(), cancel);
        QCOMPARE(samples.value("case.py::test_a").pythonVersion, "3.12.3");
        QTemporaryDir other;
        command.workingDirectory = other.path();
        const auto inOtherFolder = je::readTestConditions(path, command, QDateTime::currentDateTimeUtc(), cancel);
        const auto first = samples.value("case.py::test_a").configDigest;
        const auto second = inOtherFolder.value("case.py::test_a").configDigest;
        QVERIFY(!first.isEmpty() && !second.isEmpty() && first != second);
        QVERIFY(report.open(QIODevice::WriteOnly | QIODevice::Truncate));
        report.write(R"j([["python","private 3.12.3","pytest","prefix"],"",{"case.py::test_a":[]}])j");
        report.close();
        const auto invalid = je::readTestConditions(path, command, QDateTime::currentDateTimeUtc(), cancel);
        QVERIFY(invalid.value("case.py::test_a").pythonVersion.isEmpty());
    }

    void errorsCannotEstablishFailure() {
        const auto cases = je::parseJUnitXml(kXml);
        const auto id = cases.last().nodeId;
        const auto now = QDateTime::currentDateTimeUtc();
        const auto initial = je::observeTargets({id}, cases, 1, now);
        je::TargetEvidence evidence;
        evidence.record(initial.targets.value(id), true);
        evidence.record({je::TargetObservation::State::Passed, 2, now}, true);
        QVERIFY(evidence.change() != je::TargetEvidence::Change::Fixed);
        QCOMPARE(evidence.change(), je::TargetEvidence::Change::Recovered);
        QCOMPARE(evidence.previous.state, je::TargetObservation::State::Error);
        QCOMPARE(evidence.previous.definitionLine, 5);
        QCOMPARE(evidence.previous.failureLine, -1);
        QCOMPARE(je::observeTargets({cases[1].nodeId}, cases, 3, now).targets.value(cases[1].nodeId).failureLine, 11);
    }

    void onlyComparableReportsCanEstablishAFix() {
        using State = je::TargetObservation::State;
        using Change = je::TargetEvidence::Change;
        je::TargetObservation before{State::Failed, 1, QDateTime::currentDateTimeUtc()};
        before.node = "test_calc.py::test_cap[100]";
        before.tree = "original";
        before.conditions = {"test", "config", "fixture"};
        auto after = before;
        after.state = State::Passed;
        after.session = 2;
        after.tree = "candidate";
        je::TargetEvidence pair;
        pair.record(before, true);
        pair.record(after, false);
        QVERIFY(pair.change() != Change::Fixed);
        pair.confirm();
        QCOMPARE(pair.change(), Change::Fixed);
        before.failurePath = "test_calc.py";
        before.failureLine = 4;
        using Status = je::ReproductionStatus;
        QCOMPARE(je::compareRuns(before, after, "test_calc.py:5", "cap"), Status::Reproduced);
        QCOMPARE(je::compareRuns(before, after, "test_calc.py:4", "cap"), Status::NotReproduced);
        QCOMPARE(je::compareRuns(before, after, "test_calc.py:5", ""), Status::Unknown);
        pair.current.conditions.testDigest = "assertion";
        QCOMPARE(pair.change(), Change::Changed);
        pair.current.conditions = before.conditions;
        pair.current.conditions.fixtureDigest = "changed";
        QCOMPARE(pair.change(), Change::Changed);
        pair.current.conditions = before.conditions;
        pair.current.conditions.configDigest.clear();
        QCOMPARE(pair.change(), Change::Unknown);
        pair.current.conditions = before.conditions;
        pair.current.node = "test_calc.py::test_cap[120]";
        QCOMPARE(pair.change(), Change::Changed);
        pair.current.state = State::Skipped;
        QCOMPARE(pair.change(), Change::Skipped);
    }

    void targetedEvidenceKeepsPriorResultsAndParameters() {
        using State = je::TargetObservation::State;
        using Change = je::TargetEvidence::Change;
        je::TargetEvidence evidence;
        const auto when = QDateTime::currentDateTimeUtc();
        evidence.record({State::Failed, 1, when}, true);
        evidence.record({State::Failed, 2, when}, true);
        QCOMPARE(evidence.change(), Change::StillFailed);
        evidence.record({State::Incomplete, 3, when}, false);
        QCOMPARE(evidence.previous.session, 2);
        evidence.record({State::Passed, 4, when}, false);
        QCOMPARE(evidence.previous.session, 2);
        QCOMPARE(evidence.change(), Change::Unknown);
        evidence.confirm();
        evidence.record({State::Failed, 5, when}, true);
        QCOMPARE(evidence.change(), Change::Regressed);
        const auto results = je::parseJUnitXml(kXml);
        const QStringList ids{results.at(1).nodeId, results.at(2).nodeId, "tests/test_math.py::TestDivide::test_zero[2]"};
        const auto batch = je::observeTargets(ids, results, 6, when);
        QCOMPARE(batch.targets.value(ids.at(0)).state, State::Failed);
        QCOMPARE(batch.targets.value(ids.at(1)).state, State::Skipped);
        QCOMPARE(batch.targets.value(ids.at(2)).state, State::Missing);
        QCOMPARE(batch.unexpected.size(), 2);
    }

    void integrationListRequiresSafeExactLocalNodes() {
        const auto results = je::parseJUnitXml(kXml);
        const auto id = results.at(1).nodeId;
        const auto data = je::encodeTestList({"A #1", "v1", {id}});
        const auto list = je::decodeTestList(data);
        QVERIFY(list.has_value());
        QCOMPARE(list->ids, QStringList{id});
        QCOMPARE(je::resolveTestList(*list, results), QStringList{id});
        QVERIFY(je::resolveTestList(*list, {results.first()}).isEmpty());
        QVERIFY(je::resolveTestList(*list, {results.at(1), results.at(1)}).isEmpty());
        QVERIFY(je::resolveTestList({"A", "v1", {QString(id).replace("[1]", "[2]")}}, results).isEmpty());
        QVERIFY(!je::decodeTestList(QString(data).replace("{", "{\"command\":\"pytest\",")));
        for (const auto* path : {"../x.py", "/a.py", "--bad.py", "@options.py", "x/../t.py",
                                 "C:/a.py", "a\\b.py", "a/.. /x.py", "a.py\n"}) {
            const QString bad = QString::fromUtf8(path) + "::test_a";
            QVERIFY(!je::decodeTestList(je::encodeTestList({"A", "v1", {bad}})));
        }
    }

    void targetedResultsRequireEachExactNodeOnce() {
        const auto cases = je::parseJUnitXml(kXml);
        const QStringList ids{cases[1].nodeId};
        auto passed = cases[1];
        passed.outcome = je::TestCaseResult::Outcome::Passed;
        QCOMPARE(je::matchTestTargets(ids, {passed}).passed, 1);
        auto other = passed;
        other.nodeId.replace("test_math.py", "other.py");
        const auto wrongFile = je::matchTestTargets(ids, {other});
        QCOMPARE(wrongFile.missing, 1);
        QCOMPARE(wrongFile.extra, 1);
        other.nodeId = QString(passed.nodeId).replace("[1]", "[2]");
        QCOMPARE(je::matchTestTargets(ids, {other}).missing, 1);
        QCOMPARE(je::matchTestTargets(ids, {passed, cases[1]}).extra, 1);
        const auto mixed = je::matchTestTargets({cases[1].nodeId, cases[2].nodeId, cases[3].nodeId}, cases);
        QCOMPARE(mixed.skipped, 1);
        QCOMPARE(mixed.failed, 1);
        QCOMPARE(mixed.errors, 1);
    }

    void streamedReportsHandleCancellationInvalidXmlAndLongFailures() {
        QTemporaryFile report;
        QVERIFY(report.open());
        QVERIFY(report.write("<testsuite><testcase name='a'><failure>") > 0);
        QVERIFY(report.write(QByteArray(100000, 'x')) > 0);
        QVERIFY(report.write("test.py:32: Error</failure></testcase></testsuite>") > 0);
        QVERIFY(report.flush());
        std::atomic_bool cancel{true};
        using State = je::TestReport::State;
        QCOMPARE(je::readTestReport(report.fileName(), cancel).state, State::Cancelled);
        cancel.store(false);
        const auto read = je::readTestReport(report.fileName(), cancel);
        QCOMPARE(read.state, State::Complete);
        QCOMPARE(read.summary.failed, 1);
        QVERIFY(read.cases.first().details.endsWith("test.py:32: Error"));
        QVERIFY(read.cases.first().details.size() < 40000);
        QVERIFY(report.resize(50));
        QVERIFY(report.flush());
        QCOMPARE(je::readTestReport(report.fileName(), cancel).state, State::Invalid);
    }

    void longRerunsUseExactTargetsAndKeepRootOptions() {
        QTemporaryDir dir;
        QStringList ids;
        for (int i = 0; i < 2000; ++i) {
            ids.append(QStringLiteral("tools/test_算.py::TestGroup::test_%1[¶ x]").arg(i));
        }
        const auto report = dir.filePath("run.xml");
        const auto plan = je::prepareTestInvocation({"-X", "utf8", "-m", "pytest", "other", "-x",
                                                     "-c", "../pytest.ini", "--rootdir=.."}, ids, report);
        QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
        QVERIFY(plan.arguments.join(u' ').size() < 4096);
        QVERIFY(plan.display.size() < 2048);
        QVERIFY(!plan.arguments.contains("other"));
        QVERIFY(plan.arguments.contains("--rootdir=.."));
        QVERIFY(plan.arguments.contains("../pytest.ini"));
        QVERIFY(plan.arguments.contains("--junitxml=" + report));
        QFile targets(report + ".targets");
        QVERIFY(targets.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(targets.readAll()).split(QChar::Null), ids);
        const auto collision = je::prepareTestInvocation({"-m", "pytest"}, {"stale"}, report);
        QVERIFY(!collision.error.isEmpty());
    }

    void oneTestKeepsTheOptionsOfTheRun() {
        const QString target = "D:/work/tests/test_a.py::TestX::test_y[1]";
        QCOMPARE(je::singleTestArguments({"-X", "utf8", "-m", "pytest", "tests", "-x", "--rootdir=..", "--", "more"}, target),
                 QStringList({"-X", "utf8", "-m", "pytest", "--rootdir=..", target}));
        QCOMPARE(je::singleTestArguments({"C:/tmp/jeditor_test_runner.py", "--mode=unittest", "tests"}, target),
                 QStringList({"C:/tmp/jeditor_test_runner.py", "--mode=unittest", target}));
    }

    void failuresAreWrittenOutWithTheirPlace() {
        auto results = je::parseJUnitXml(kXml);
        const QString text = je::failuresText(results, 5);
        QVERIFY(text.startsWith("FAILED tests/test_math.py::TestDivide::test_zero[1]\nat tests/test_math.py:12\n"));
        QVERIFY(text.contains("ERROR tests/test_io.py::test_error\nE boom"));
        QVERIFY(!text.contains("test_add") && !text.contains("test_skip"));
        QVERIFY(je::failuresText(results, 1).endsWith("… and 1 more failed tests"));
        results[1].details = QString(100000, u'x') + "the end";
        const QString longText = je::failuresText(results, 1);
        QVERIFY(longText.size() < 4000 && longText.contains("the end"));
        QCOMPARE(je::failuresText({results[0]}, 5), QString());
    }

    void junitXmlBecomesResultsWithNodeIds() {
        const QList<je::TestCaseResult> results = je::parseJUnitXml(kXml);
        QCOMPARE(results.size(), 4);
        QCOMPARE(results[0].nodeId, QString("tests/test_math.py::test_add"));
        QCOMPARE(results[0].outcome, je::TestCaseResult::Outcome::Passed);
        QCOMPARE(results[0].line, 3);
        QCOMPARE(results[1].className, QString("TestDivide"));
        QCOMPARE(results[1].nodeId, QString("tests/test_math.py::TestDivide::test_zero[1]"));
        QCOMPARE(results[1].outcome, je::TestCaseResult::Outcome::Failed);
        QVERIFY(results[1].details.contains("assert 1 == 2"));
        QCOMPARE(results[2].outcome, je::TestCaseResult::Outcome::Skipped);
        QCOMPARE(results[2].message, QString("not on Windows"));
        QCOMPARE(results[3].outcome, je::TestCaseResult::Outcome::Error);
        const je::TestRunSummary summary = je::summarize(results);
        QCOMPARE(summary.passed, 1);
        QCOMPARE(summary.failed, 1);
        QCOMPARE(summary.errors, 1);
        QCOMPARE(summary.skipped, 1);
        QVERIFY(je::parseJUnitXml("not xml").isEmpty());
    }

    void theFailingLineIsFoundInTheTraceback() {
        const auto location = je::failureLocation(je::parseJUnitXml(kXml)[1].details);
        QVERIFY(location.has_value());
        QCOMPARE(location->first, QString("tests/test_math.py"));
        QCOMPARE(location->second, 11);
        QVERIFY(!je::failureLocation("no location here").has_value());
        QCOMPARE(je::failureLocation("C:\\p\\a.py:3: in f\nC:\\p\\b.py:9: Error")->first, QString("C:\\p\\b.py"));
    }

    void commandPiecesAreBuilt() {
        QCOMPARE(je::pytestPrefix({"-X", "utf8", "-m", "pytest", "tests", "-x"}), (QStringList{"-X", "utf8", "-m", "pytest"}));
        QCOMPARE(je::pytestPrefix({"script.py"}), (QStringList{"-m", "pytest"}));
        QCOMPARE(je::junitArguments("r.xml"), (QStringList{"--junitxml=r.xml", "-o", "junit_family=xunit1"}));
    }
};

QTEST_GUILESS_MAIN(TestPytestResults)
#include "test_pytest_results.moc"
