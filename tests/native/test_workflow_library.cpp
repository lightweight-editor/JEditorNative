#include "core/WorkflowLibrary.h"

#include <QtTest>

using namespace je;

class TestWorkflowLibrary : public QObject {
    Q_OBJECT

    const WorkflowDefinition plan_{
        .id = "refund", .name = "Refund review", .inputs = {{"focus", "Which customer?"}},
        .steps = {{.id = "review", .goal = "Review {{input.focus}}",
                   .task = WorkflowHandoff{.role = PartRole::Review, .scope = {"billing.py"},
                                           .criteria = {{"one", "Check A"}, {"two", "Check B"}}}},
                  {.id = "tests", .goal = "Test", .needs = {"review"},
                   .task = WorkflowCheck{.slot = "tests", .mode = WorkflowCheck::Mode::Full}}}};

private slots:
    void versionsAndConflictingWriters() {
        QTemporaryDir dir;
        WorkflowLibrary library{dir.path()};
        const auto first = workflowDigest(plan_);
        QVERIFY(!first.isEmpty());
        QVERIFY(library.list().isEmpty());
        QVERIFY(library.save(plan_, {}, plan_).isEmpty());
        QCOMPARE(library.list().size(), 1);
        const auto old = library.current(plan_.id);
        QVERIFY(old.error.isEmpty());
        QCOMPARE(old.digest, first);
        QCOMPARE(old.base, first);
        QVERIFY(library.save(plan_, old.revision).isEmpty());
        QCOMPARE(library.versions(plan_.id).size(), 1);
        auto edit = plan_;
        edit.name = "Edited";
        QVERIFY(!library.save(edit, {}).isEmpty());
        QVERIFY(library.save(edit, old.revision).isEmpty());
        QVERIFY(!library.archive(old, true).isEmpty());
        QVERIFY(!library.save(plan_, old.revision).isEmpty());
        auto next = library.current(plan_.id);
        QCOMPARE(next.base, first);
        QCOMPARE(next.name, edit.name);
        QCOMPARE(next.digest, workflowDigest(edit));
        QCOMPARE(library.versions(edit.id).size(), 2);
        const auto restore = library.load(edit.id, first);
        QVERIFY(restore.plan);
        QVERIFY(library.archive(next, true).isEmpty());
        next = library.current(plan_.id);
        QVERIFY(next.archived);
        QVERIFY(library.load(edit.id, next.digest).plan);
        QVERIFY(library.save(*restore.plan, next.revision).isEmpty());
        next = library.current(plan_.id);
        QVERIFY(!next.archived);
        QCOMPARE(next.digest, first);
        QCOMPARE(library.versions(plan_.id).size(), 2);
    }

    void lostVersionAndTeamCopy() {
        QTemporaryDir dir;
        WorkflowLibrary library{dir.filePath("personal")};
        const auto target = dir.filePath("team.workflow.json");
        const auto digest = workflowDigest(plan_);
        QVERIFY(!library.load("../other", digest).plan);
        QVERIFY(!library.current("../other").error.isEmpty());
        QVERIFY(!WorkflowLibrary{}.save(plan_, {}).isEmpty());
        QVERIFY(!library.repair(plan_, QByteArray(32, 'b')).isEmpty());
        QVERIFY(library.repair(plan_, digest).isEmpty());
        QVERIFY(library.load(plan_.id, digest).plan);
        QVERIFY(library.list().isEmpty());
        QVERIFY(exportWorkflow(target, plan_).isEmpty());
        QVERIFY(!exportWorkflow(target, plan_).isEmpty());
        QVERIFY(exportWorkflow(dir.filePath("ignore.json"), plan_).isEmpty());
        QCOMPARE(teamWorkflowFiles(dir.path()), QStringList{target});
        const auto loaded = readWorkflowFile(target);
        QVERIFY(loaded.plan);
        QCOMPARE(workflowDigest(*loaded.plan), digest);
        QTemporaryDir other;
        const auto copy = readWorkflowFile(target, other.path());
        QVERIFY2(copy.plan, qPrintable(copy.error));
        QCOMPARE(workflowDigest(*copy.plan), digest);
        const auto bytes = encodeWorkflow(*loaded.plan);
        QVERIFY(!bytes.contains(dir.path().toUtf8()));
        QVERIFY(!bytes.contains("receipt"));
        QVERIFY(!bytes.contains("attempt"));
        QVERIFY(!bytes.contains("command"));
    }

    void reportReferencesStayLocal() {
        QTemporaryDir dir;
        WorkflowLibrary library{dir.path()};
        const auto digest = workflowDigest(plan_);
        WorkflowImportNotes notes;
        notes.sources.append({QByteArray(32, 'b'), {1, 4}, 3, 1, 0, 5, 1, 2});
        notes.sources[0].origin = dir.filePath("local-source.md");
        notes.sources[0].bytes = 123;
        QVERIFY(library.save(plan_, {}, {}, notes).isEmpty());
        const auto saved = library.notes(plan_.id, digest);
        QCOMPARE(saved.summary(), notes.summary());
        QVERIFY(saved.sources.first().origin.isEmpty());
        QCOMPARE(saved.sources.first().bytes, 0);
        const auto plan = library.load(plan_.id, digest);
        QVERIFY(plan.plan);
        QCOMPARE(encodeWorkflow(*plan.plan), encodeWorkflow(plan_));
        QCOMPARE(library.versions(plan_.id).size(), 1);
        const auto current = library.current(plan_.id);
        notes.sources[0].failed = 2;
        QVERIFY(library.save(plan_, current.revision, {}, notes).isEmpty());
        QCOMPARE(library.notes(plan_.id, digest).sources.first().failed, 2);
        QCOMPARE(library.current(plan_.id).digest, digest);
    }

    void mergeChangesById() {
        auto mine = plan_;
        mine.name = "Local";
        std::get<WorkflowHandoff>(mine.steps[0].task).criteria[0].text = "Local A";
        auto theirs = plan_;
        theirs.inputs[0].label = "Which account?";
        auto& criteria = std::get<WorkflowHandoff>(theirs.steps[0].task).criteria;
        criteria[1].text = "Source B";
        criteria.swapItemsAt(0, 1);
        const auto merged = mergeWorkflow(plan_, mine, theirs);
        QVERIFY2(merged.plan, qPrintable(merged.error));
        QCOMPARE(merged.unresolved, 0);
        QCOMPARE(merged.plan->name, mine.name);
        QCOMPARE(merged.plan->inputs.front().label, theirs.inputs.front().label);
        const auto& combined = merged.plan->steps.first().handoff()->criteria;
        QCOMPARE(combined[0].text, QString("Source B"));
        QCOMPARE(combined[1].text, QString("Local A"));
        QCOMPARE(merged.differences.size(), 5);
        QCOMPARE(mergeWorkflow(plan_, plan_, plan_).differences.size(), 0);
    }

    void requireExplicitChoice() {
        auto mine = plan_;
        mine.steps[0].goal = "Local {{input.focus}}";
        auto incoming = plan_;
        incoming.steps[0].goal = "Incoming {{input.focus}}";
        auto conflict = mergeWorkflow(plan_, mine, incoming);
        QCOMPARE(conflict.unresolved, 1);
        QVERIFY(!conflict.plan);
        QCOMPARE(conflict.differences.front().path, QString("steps/review/goal"));
        using Side = WorkflowChoiceSide;
        auto chosen = mergeWorkflow(plan_, mine, incoming, {{"steps/review/goal", Side::Incoming}});
        QVERIFY(chosen.plan);
        QCOMPARE(workflowDigest(*chosen.plan), workflowDigest(incoming));
        auto unknown = mergeWorkflow({}, mine, incoming);
        QCOMPARE(unknown.unresolved, 1);
        QVERIFY(!unknown.plan);
        incoming.steps.removeLast();
        mine.steps.last().goal = "New test";
        conflict = mergeWorkflow(plan_, mine, incoming);
        QCOMPARE(conflict.unresolved, 2);
        chosen = mergeWorkflow(plan_, mine, incoming,
                               {{"steps/review/goal", Side::Local}, {"steps/tests", Side::Local}});
        QVERIFY2(chosen.plan, qPrintable(chosen.error));
        QCOMPARE(workflowDigest(*chosen.plan), workflowDigest(mine));
    }

    void validateMergedGraph() {
        auto base = plan_;
        base.steps[1].needs.clear();
        auto mine = base;
        mine.steps[0].needs = {"tests"};
        auto merged = mergeWorkflow(base, mine, plan_);
        QVERIFY(!merged.plan);
        QVERIFY(!merged.error.isEmpty());
        auto changed = plan_;
        changed.id = "unrelated";
        QVERIFY(!mergeWorkflow(plan_, plan_, changed).plan);
    }
};

QTEST_GUILESS_MAIN(TestWorkflowLibrary)
#include "test_workflow_library.moc"
