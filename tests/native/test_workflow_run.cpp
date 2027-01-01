#include "core/WorkflowRunFile.h"

#include <QtTest>

using namespace je;
using Action = WorkflowAction;
using Outcome = WorkflowOutcome;
using State = WorkflowState;

class TestWorkflowRun : public QObject {
    Q_OBJECT
    const WorkflowDefinition plan_{
        .id = "refund", .name = "Refund",
        .steps = {{.id = "test", .goal = "Verify", .needs = {"both"}, .task = WorkflowCheck{.slot = "check"}},
                  {.id = "cache", .goal = "Fix", .task = WorkflowHandoff{}},
                  {.id = "tests", .goal = "Add cases", .task = WorkflowHandoff{.role = PartRole::Test}},
                  {.id = "both", .goal = "Review both", .needs = {"cache", "tests"}}}};
    const QByteArray version_ = QByteArray(32, 'a');
    const QString tree_ = QString(40, u'a');

private slots:
    void dependsOnProofNotReply() {
        auto run = WorkflowRun::start("/repo", plan_, version_);
        WorkflowSample sample{.tree = tree_};
        auto board = run.inspect(plan_, sample);
        QCOMPARE(board.rows.value("both").waitingFor.size(), 2);
        QVERIFY(!board.canAccept);
        QVERIFY(run.prepare(plan_, "test", Action::Check, sample).isEmpty());
        QVERIFY(run.prepare(plan_, "test", Action::Confirm, sample).isEmpty());
        const auto pasted = run.prepare(plan_, "cache", Action::Deliver, sample);
        QVERIFY(!pasted.isEmpty());
        QVERIFY(run.prepare(plan_, "cache", Action::Deliver, sample).isEmpty());
        QVERIFY(run.record(pasted, {Outcome::Pasted, 4}));
        QVERIFY(run.record(pasted, {Outcome::Pasted, 4}));
        QVERIFY(!run.record(pasted, {Outcome::Pasted, 5}));
        QCOMPARE(run.attempts.size(), 1);
        QCOMPARE(run.inspect(plan_, sample).rows.value("cache").state, State::Review);
        sample.verified.insert(pasted);
        QCOMPARE(run.inspect(plan_, sample).rows.value("both").waitingFor.size(), 2);
        const auto confirmed = run.prepare(plan_, "cache", Action::Confirm, sample);
        QVERIFY(!confirmed.isEmpty());
        sample.verified.insert(confirmed);
        const auto second = run.prepare(plan_, "tests", Action::TakeOver, sample);
        QVERIFY(!second.isEmpty());
        QCOMPARE(run.inspect(plan_, sample).rows.value("both").waitingFor, QStringList{"tests"});
        const auto done = run.prepare(plan_, "tests", Action::Confirm, sample);
        QVERIFY(!done.isEmpty());
        sample.verified.insert(done);
        QCOMPARE(run.inspect(plan_, sample).rows.value("both").state, State::Ready);
    }

    void orderAndInvalidation() {
        auto plan = plan_;
        std::get<WorkflowCheck>(plan.steps[0].task).mode = WorkflowCheck::Mode::Ordered;
        auto run = WorkflowRun::start("/repo", plan, version_);
        WorkflowSample sample{.tree = tree_};
        const auto baseline = run.prepare(plan, "test", Action::Baseline, sample);
        QVERIFY(!baseline.isEmpty());
        QVERIFY(run.record(baseline, {Outcome::Passed}));
        QVERIFY(run.last("test") == nullptr);
        for (const QString id : {"cache", "tests"}) {
            QVERIFY(!run.prepare(plan, id, Action::TakeOver, sample).isEmpty());
            sample.verified.insert(run.prepare(plan, id, Action::Confirm, sample));
        }
        sample.verified.insert(run.prepare(plan, "both", Action::Confirm, sample));
        QVERIFY(!sample.verified.contains(QString()));
        const auto test = run.prepare(plan, "test", Action::Check, sample);
        QVERIFY(!test.isEmpty());
        QVERIFY(!run.accept(plan, sample));
        QVERIFY(!run.record(test, {Outcome::Pasted, 1}));
        QVERIFY(run.record(test, {Outcome::Passed}));
        QVERIFY(!run.accept(plan, sample));
        sample.verified.insert(test);
        QVERIFY(run.inspect(plan, sample).canAccept);
        auto done = run;
        QVERIFY(done.accept(plan, sample));
        QVERIFY(!done.setStatus(WorkflowStatus::Active));
        QCOMPARE(done.acceptedTree, tree_);
        auto changed = sample;
        changed.tree = QString(40, u'b');
        QVERIFY(!run.accept(plan, changed));
        QCOMPARE(run.inspect(plan, changed).rows.value("tests").state, State::Stale);
        QVERIFY(!run.accept(plan, {.tree = tree_}));
        QVERIFY(!run.prepare(plan, "cache", Action::Return, sample).isEmpty());
        QCOMPARE(run.inspect(plan, sample).rows.value("both").state, State::Waiting);
        QVERIFY(!run.prepare(plan, "cache", Action::TakeOver, sample).isEmpty());
        sample.verified.insert(run.prepare(plan, "cache", Action::Confirm, sample));
        auto board = run.inspect(plan, sample);
        QCOMPARE(board.rows.value("both").state, State::Stale);
        QCOMPARE(board.rows.value("test").state, State::Waiting);
        QCOMPARE(board.rows.value("tests").state, State::Complete);
    }

    void durableReservationAndRecovery() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto config = dir.path();
        const QString project = dir.filePath("project");
        auto run = WorkflowRun::start(project, plan_, version_);
        const WorkflowSample sample{.tree = tree_};
        QString key;
        {
            WorkflowRunFile owner(config, project, run.id);
            QVERIFY(owner.create(run).isEmpty());
            key = run.prepare(plan_, "cache", Action::Deliver, sample);
            QVERIFY(!key.isEmpty());
            QVERIFY(owner.save(run).isEmpty());
            const auto bytes = encodeWorkflowRun(run);
            QVERIFY(!bytes.contains("Fix"));
            QVERIFY(!bytes.contains(project.toUtf8()));
            QVERIFY(!decodeWorkflowRun(QByteArray(bytes).replace("\"step\":", "\"step\":\"other\",\"step\":")));
            QVERIFY(!decodeWorkflowRun(QByteArray(bytes).replace("run/1", "run/2")));
            WorkflowRunFile viewer(config, project, run.id);
            WorkflowRun observed;
            QVERIFY(viewer.open(observed).isEmpty());
            QVERIFY(!viewer.writable());
            QVERIFY(!viewer.save(observed).isEmpty());
            QVERIFY(!viewer.remove().isEmpty());
            QCOMPARE(observed.last("cache")->id, key);
        }
        QCOMPARE(WorkflowRunFile::list(config, project).size(), 1);
        QCOMPARE(WorkflowRunFile::list(config, project).first().unresolved, 1);
        QVERIFY(WorkflowRunFile::list(config, dir.filePath("other")).isEmpty());
        WorkflowRunFile file(config, project, run.id);
        WorkflowRun reopened;
        QVERIFY(file.open(reopened).isEmpty());
        QVERIFY(file.writable());
        QVERIFY(reopened.prepare(plan_, "cache", Action::Deliver, sample).isEmpty());
        QVERIFY(!reopened.setStatus(WorkflowStatus::Cancelled));
        QVERIFY(reopened.setStatus(WorkflowStatus::Paused));
        QVERIFY(reopened.prepare(plan_, "tests", Action::Deliver, sample).isEmpty());
        QVERIFY(reopened.record(key, {Outcome::Unverified}));
        QVERIFY(!reopened.record(key, {Outcome::Pasted, 17}));
        QVERIFY(reopened.setStatus(WorkflowStatus::Active));
        QCOMPARE(reopened.inspect(plan_, sample).rows.value("cache").state, State::Review);
        QVERIFY(reopened.prepare(plan_, "cache", Action::Confirm, sample).isEmpty());
        QVERIFY(file.save(reopened).isEmpty());
        QVERIFY(file.remove().isEmpty());
        QVERIFY(WorkflowRunFile::list(config, project).isEmpty());
    }

    void refusesChangedProgress() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto run = WorkflowRun::start("/project", plan_, version_);
        WorkflowRunFile outside(dir.path(), "/project", "../bad");
        QVERIFY(!outside.create(run).isEmpty());
        WorkflowRunFile file(dir.path(), "/project", run.id);
        QVERIFY(file.create(run).isEmpty());
        QSaveFile other(file.path());
        QVERIFY(other.open(QIODevice::WriteOnly));
        QCOMPARE(other.write("incomplete"), 10);
        QVERIFY(other.commit());
        QVERIFY(!file.save(run).isEmpty());
        QVERIFY(!file.remove().isEmpty());
        QVERIFY(!file.open(run).isEmpty());
        QVERIFY(!file.writable());
        const auto rows = WorkflowRunFile::list(dir.path(), "/project");
        QCOMPARE(rows.size(), 1);
        QVERIFY(!rows.first().readable);
    }
};

QTEST_GUILESS_MAIN(TestWorkflowRun)
#include "test_workflow_run.moc"
