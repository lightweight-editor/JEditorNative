#include "core/WorkflowRunFile.h"
#include "core/WorkflowAssignments.h"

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
    void projectionAndOrder() {
        auto plan = plan_;
        plan.inputs = {{"issue", "What failed?"}};
        plan.steps[1].goal = "Investigate {{input.issue}}";
        auto& fix = std::get<WorkflowHandoff>(plan.steps[1].task);
        fix.scope = {"billing.py", "!test_order.py"};
        fix.criteria = {{"one", "Fix {{input.issue}}"}, {"two", "Isolate customers"}};
        auto& tests = std::get<WorkflowHandoff>(plan.steps[2].task);
        tests.scope = {"test_order.py", "!billing.py"};
        tests.criteria = {{"one", "Add a case"}};
        auto& check = std::get<WorkflowCheck>(plan.steps[0].task);
        check.mode = WorkflowCheck::Mode::Ordered;
        check.order = {{"test_order.py::test_currency", "test_order.py::test_refund[demo-17]"}, 1};
        QVERIFY(!expandWorkflow(plan, {}));
        QVERIFY(!expandWorkflow(plan, {{"issue", "a\nb"}}));
        const auto current = expandWorkflow(plan, {{"issue", "refund"}});
        QVERIFY(current);
        QCOMPARE(current->steps.at(1).goal, QString("Investigate refund"));
        QCOMPARE(current->steps.at(1).handoff()->criteria.first().text, QString("Fix refund"));
        const auto single = expandWorkflow(plan, {{"issue", "{{input.issue}}"}});
        QVERIFY(single);
        QCOMPARE(single->steps[1].goal, plan.steps[1].goal);
        QCOMPARE(workflowSequenceSteps(plan, "cache"), QStringList{"test"});
        auto stage = prepareWorkflowStage(*current, {"cache", "tests"}, {});
        QVERIFY2(stage.error.isEmpty(), qPrintable(stage.error));
        auto& team = stage.team;
        QCOMPARE(team.parts.size(), 2);
        QCOMPARE(stage.assignments.owner(team, 1), QString("tests"));
        QVERIFY(!stage.assignments.issues(team, "cache").isEmpty());
        for (const auto& conflict : reviewAssignments(team))
            QVERIFY(team.agree(conflict, conflict.leftWrites ? ScopeChoice::LeftEdits : ScopeChoice::RightEdits));
        QVERIFY(stage.assignments.issues(team, "cache").isEmpty());
        auto changed = team;
        const int row = changed.addScope(0, "!test_order.py");
        QVERIFY(changed.assign(0, row, false));
        QVERIFY(!stage.assignments.issues(changed, "cache").isEmpty());
        QVERIFY(!prepareWorkflowStage(*current, {"cache"}, team).error.isEmpty());
        QCOMPARE(team.draft(0).goal, QString("Investigate refund"));
        QCOMPARE(team.draft(0).criteria().size(), 2);
        const auto packet = workflowPacket(current->steps.at(1), tree_, &check.order);
        QVERIFY2(packet.error.isEmpty(), qPrintable(packet.error));
        const auto handoff = decodePackage(encodePackage(packet.package));
        QVERIFY(handoff.package);
        QVERIFY(packet.sequence);
        const auto sequence = decodeSequence(encodeSequence(*packet.sequence));
        QVERIFY(sequence.package);
        QVERIFY(sequenceMismatch(*handoff.package, *sequence.package).isEmpty());
        QCOMPARE(sequence.package->orders.at(1).target, 1);
        QCOMPARE(sequence.package->orders.at(2).nodes.first(), check.order.nodes.last());
        const auto draft = workflowPacketDraft(*handoff.package);
        QCOMPARE(draft.goal, QString("Investigate refund"));
        QCOMPARE(draft.criteria().size(), 2);
        QCOMPARE(draft.scope(), fix.scope);
        QVERIFY(draft.testIds().isEmpty());
    }

    void limitAndContext() {
        auto plan = plan_;
        for (auto& step : plan.steps) {
            if (auto* work = std::get_if<WorkflowHandoff>(&step.task)) {
                work->criteria = {{"one", "Check"}};
                work->scope = {step.id + ".py"};
            }
        }
        const HandoffDraft context{.goal = "Selected", .items = {{HandoffItem::Kind::Comment, "Location", "Selected", 4}}};
        auto stage = prepareWorkflowStage(plan, {"cache", "tests"}, {}, context, "tests");
        QVERIFY(stage.error.isEmpty());
        QVERIFY(stage.team.draft(0).commentIds().isEmpty());
        QCOMPARE(stage.team.draft(1).commentIds(), QList<int>{4});
        QVERIFY(!prepareWorkflowStage(plan, {"cache"}, {}, context, "tests").error.isEmpty());
        QVERIFY(!prepareWorkflowStage(plan, {"cache", "cache"}, {}).error.isEmpty());
        QVERIFY(!prepareWorkflowStage(plan, {"cache", "tests", "a", "b", "c", "d"}, {}).error.isEmpty());
        auto noOwner = stage.team;
        const int row = *stage.assignments.rows.value("cache").cbegin();
        QVERIFY(noOwner.assign(0, row, false));
        QVERIFY(!stage.assignments.issues(noOwner, "cache").isEmpty());
    }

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
