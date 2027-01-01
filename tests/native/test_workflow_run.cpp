#include "core/WorkflowRunFile.h"
#include "core/WorkflowAssignments.h"
#include "core/WorkflowExchange.h"
#include "core/WorkflowFormat.h"

#include <QtTest>

using namespace je;
using Action = WorkflowAction;
using Outcome = WorkflowOutcome;
using State = WorkflowState;
using Record = WorkflowRecording;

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
        QVERIFY(!expandWorkflow(plan, {{"issue", "token=example"}}));
        auto joined = plan;
        joined.steps[1].goal = "Authorization: Bearer {{input.issue}}";
        QVERIFY(!expandWorkflow(joined, {{"issue", "example-session"}}));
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
        auto altered = team;
        altered.parts.first().goal = "Different work";
        QVERIFY(!stage.assignments.issues(altered, "cache").isEmpty());
        altered = team;
        altered.parts.first().role = PartRole::Test;
        QVERIFY(!stage.assignments.issues(altered, "cache").isEmpty());
        altered = team;
        QVERIFY(altered.addScope(0, "outside.py") >= 0);
        QVERIFY(!stage.assignments.issues(altered, "cache").isEmpty());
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

    void draftTemplateUsesRelativePathsWithoutLocalObservations() {
        using Kind = HandoffItem::Kind;
        HandoffDraft context{.goal = {}, .session = 12, .items = {
            {Kind::Comment, "private-id", "private-comment", 8},
            {Kind::Failure, "private-label", "private-trace", 0, "tests/test_cart.py::test_price[private-value]"},
            {Kind::Failure, "x", "x", 0, "/private/test.py::test"},
            {Kind::Path, "x", "ignored.py", 0, {}, false, false},
            {Kind::DebugStop, "x", "private-stop"}}};
        const auto plan = workflowDraftTemplate(context, {{8, "cart.py"}});
        QCOMPARE(plan.steps.size(), 2);
        const auto* work = plan.steps.first().handoff();
        QVERIFY(work);
        QCOMPARE(work->role, PartRole::Review);
        QCOMPARE(work->scope, (QStringList{"cart.py", "tests/test_cart.py"}));
        QVERIFY(!work->criteria.isEmpty());
        QCOMPARE(plan.steps.last().check()->mode, WorkflowCheck::Mode::Full);
        QCOMPARE(plan.steps.last().needs, QStringList{plan.steps.first().id});
        QVERIFY(workflowProblem(plan).isEmpty());
        QVERIFY(!encodeWorkflow(plan).contains("private"));
        context.goal = "Investigate";
        context.items.append({Kind::Scope, {}, "src/"});
        context.items.append({Kind::Criterion, {}, "Preserve rounding"});
        const auto explicitPlan = workflowDraftTemplate(context, {});
        const auto stage = prepareWorkflowStage(explicitPlan, {"handoff"}, {}, context, "handoff");
        QVERIFY(!stage.error.isEmpty());
        context.items.removeIf([](const auto& item) { return item.kind != Kind::Criterion && item.kind != Kind::Scope; });
        const auto allowed = prepareWorkflowStage(explicitPlan, {"handoff"}, {}, context, "handoff");
        QVERIFY2(allowed.error.isEmpty(), qPrintable(allowed.error));
        QCOMPARE(allowed.team.draft(0).goal, context.goal);
        QCOMPARE(allowed.team.draft(0).criteria().size(), 1);
    }

    void allowedFiles() {
        const QStringList rules{"pkg/", "!pkg/private/", "tests.py", "!local.py"};
        QVERIFY(workflowAllowsEdit(rules, "pkg/refund.py"));
        QVERIFY(workflowAllowsEdit(rules, "tests.py"));
        QVERIFY(!workflowAllowsEdit(rules, "pkg/private/refund.py"));
        QVERIFY(!workflowAllowsEdit(rules, "pkg2/refund.py"));
        QVERIFY(!workflowAllowsEdit(rules, "tests.py.bak"));
        QVERIFY(!workflowAllowsEdit(rules, "local.py"));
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

    void twoWindowsExchangeAndCorrectReplies() {
        QTemporaryDir dir;
        const auto path = dir.filePath("task.json");
        const auto order = dir.filePath("order.json");
        const WorkflowStep step{.id = "fix", .goal = "Fix", .task = WorkflowHandoff{.scope = {"a.py"}, .criteria = {{"limit", "Check"}}}};
        const SequencePlan plan{{"a.py::test_one", "a.py::test_two"}, 1};
        const auto packet = workflowPacket(step, tree_, &plan);
        QVERIFY(!writeWorkflowPacket(packet, path, path).error.isEmpty());
        QVERIFY(!QFileInfo::exists(path));
        const auto sent = writeWorkflowPacket(packet, path, order);
        QVERIFY2(sent.error.isEmpty(), qPrintable(sent.error));
        QCOMPARE(sent.source, reference(packet.package));
        QVERIFY(!writeWorkflowPacket(packet, path, order).error.isEmpty());
        QTemporaryDir other;
        const auto opened = loadPackage(path, other.path());
        QVERIFY(opened.package);
        const auto sequence = decodeSequence(readCopy(order));
        QVERIFY(sequence.package);
        QVERIFY(sequenceMismatch(*opened.package, *sequence.package).isEmpty());
        ReplySheet reply{.id = "first", .source = sent.source, .items = {
            {.id = "limit", .state = ReplyState::Clarify, .note = "which maximum?"}}};
        const auto first = dir.filePath("first.reply.json");
        QVERIFY(saveNewCopy(first, encodeReply(reply)).isEmpty());
        WorkflowExchange box;
        auto old = sent.source;
        old.id = "expired";
        QVERIFY(!box.add(old, path, first, dir.path()).isEmpty());
        QVERIFY(box.replies.isEmpty());
        QVERIFY(box.add(sent.source, path, first, dir.path()).isEmpty());
        QVERIFY(box.add(sent.source, path, first, dir.path()).isEmpty());
        const auto relocated = dir.filePath("moved.reply.json");
        QVERIFY(QFile::rename(first, relocated));
        QVERIFY(!box.verify(dir.path()).isEmpty());
        QVERIFY(box.add(sent.source, path, relocated, dir.path()).isEmpty());
        QCOMPARE(box.files.size(), 1);
        QVERIFY(box.verify(dir.path()).isEmpty());
        QCOMPARE(box.replies.size(), 1);
        QVERIFY(!box.gaps().isEmpty());
        reply.id = "revision";
        reply.previous = "first";
        reply.items[0].state = ReplyState::Changed;
        const auto second = dir.filePath("second.reply.json");
        QVERIFY(saveNewCopy(second, encodeReply(reply)).isEmpty());
        QVERIFY(box.add(sent.source, path, second, dir.path()).isEmpty());
        QVERIFY(box.gaps().isEmpty());
        reply.previous.clear();
        reply.id = "disagrees";
        reply.items[0].state = ReplyState::Unneeded;
        const auto third = dir.filePath("third.reply.json");
        QVERIFY(saveNewCopy(third, encodeReply(reply)).isEmpty());
        QVERIFY(box.add(sent.source, path, third, dir.path()).isEmpty());
        QCOMPARE(box.disputed(), QStringList{"limit"});
        box.decisions.insert("limit", "Checked locally");
        QVERIFY(box.gaps().isEmpty());
        QVERIFY(box.verify(dir.path()).isEmpty());
        QVERIFY(QFile::remove(second));
        QVERIFY(!box.verify(dir.path()).isEmpty());
        box.forget();
        QVERIFY(box.replies.isEmpty());
        QVERIFY(box.verify(dir.path()).isEmpty());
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
        QCOMPARE(run.record(pasted, {Outcome::Pasted, 4}), Record::Stored);
        QCOMPARE(run.record(pasted, {Outcome::Pasted, 4}), Record::Duplicate);
        auto disputed = run;
        QCOMPARE(disputed.record(pasted, {Outcome::Pasted, 5}), Record::Conflict);
        QCOMPARE(disputed.attempts.last().result.outcome, Outcome::Unverified);
        QVERIFY(disputed.prepare(plan_, "cache", Action::Confirm, sample).isEmpty());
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
        QCOMPARE(run.record(baseline, {Outcome::Passed}), Record::Stored);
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
        QCOMPARE(run.record(test, {Outcome::Pasted, 1}), Record::Rejected);
        QCOMPARE(run.record(test, {Outcome::Passed}), Record::Stored);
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
        QCOMPARE(reopened.record(key, {Outcome::Unverified}), Record::Stored);
        QCOMPARE(reopened.record(key, {Outcome::Pasted, 17}), Record::Rejected);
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
