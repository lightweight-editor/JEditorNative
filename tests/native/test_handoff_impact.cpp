#include "core/HandoffGaps.h"
#include "core/HandoffTeam.h"
#include "core/WorktreeComparison.h"

#include <QtTest>

class TestHandoffImpact final : public QObject {
    Q_OBJECT
private slots:
    void tracesOnlyExplicitLinksAndTheirDependents() {
        je::HandoffTeam team;
        for (const auto& label : {"Logic", "Tests", "Review", "Unrelated"}) {
            const int row = static_cast<int>(team.source.items.size());
            team.source.items.append({je::HandoffItem::Kind::Criterion, "Check", label});
            QVERIFY(team.add(label, je::PartRole::Fix));
            QVERIFY(team.assign(row, row, true));
        }
        QVERIFY(team.waitFor(1, 0, true));
        QVERIFY(team.waitFor(2, 1, true));
        je::IntegrationReport report;
        report.tree = "destination";
        report.items = {{.path = "logic.py", .source = "A", .baseStart = 4}};
        const auto ref = je::changeRef(report, report.items.first());
        QVERIFY(je::traceChange(team, ref).rows.isEmpty());
        team.checks[0].links = {ref};
        team.checks[0].orders = {{4, 5, 6}};
        team.checks[1].orders = {{4, 8}};
        team.source.items[2].sequenceSession = 9;
        team.source.items[3].sequenceSession = 11;
        const auto trace = je::traceChange(team, ref);
        QCOMPARE(trace.rows, QList<int>{0});
        QCOMPARE(trace.owners, QList<int>{0});
        QCOMPARE(trace.downstream, QList<int>({1, 2}));
        QCOMPARE(trace.trials, QList<int>({4, 5, 6, 8, 9}));
        QVERIFY(team.assign(1, 0, true));
        const auto shared = je::traceChange(team, ref);
        QCOMPARE(shared.downstream, QList<int>({1, 2}));
        QVERIFY(shared.trials.contains(8));
        report.tree = "new";
        const auto changed = je::changeRef(report, report.items.first());
        QVERIFY(je::traceChange(team, changed).trials.isEmpty());
        QVERIFY(!je::satisfiesChanges(report, {ref}));
    }

    void privateAndResolvedItemsStayOutOfReturns() {
        je::HandoffTeam team;
        using Kind = je::HandoffItem::Kind;
        team.source.items = {{Kind::Criterion, "Pricing", "round totals"}, {Kind::Criterion, "Hidden", "unrelated"},
                             {Kind::DebugStop, "Local", "secret variable"}};
        QVERIFY(team.add("A", je::PartRole::Fix) && team.add("B", je::PartRole::Test));
        for (int row = 0; row < 3; ++row) {
            team.checks[row].owner = row == 1 ? 1 : 0;
            QVERIFY(team.assign(team.checks.value(row).owner, row, true));
        }
        team.parts[0].receipt = 10;
        team.parts[1].receipt = 11;
        je::IntegrationReport report;
        report.tree = "current";
        report.items = {{.path = "round.py", .source = "/private/A", .baseStart = 5, .baseCount = 1, .status = je::IntegrationStatus::Missing},
                        {.path = "other.py", .status = je::IntegrationStatus::Same},
                        {.path = "unknown.py", .status = je::IntegrationStatus::Unknown},
                        {.path = "declined.py", .status = je::IntegrationStatus::Same, .decision = je::IntegrationDecision::Declined}};
        for (const auto& item : report.items) team.checks[0].links.append(je::changeRef(report, item));
        team.checks[0].integration = true;
        team.questions.append({.source = "private", .question = "when to round?", .rows = {0}});
        team.questions.append({.question = "settled", .answer = "yes", .rows = {0}});
        team.questions.append({.question = "unrelated", .rows = {1}});
        const je::RemainingWork work{"current", {{0, {"gap A"}}, {1, {"gap B"}}, {2, {"secret gap"}}}, {}};
        auto draft = je::gapDraft(team, 0, &report, work);
        QCOMPARE(draft.source, 10);
        QCOMPARE(draft.purpose, je::HandoffPurpose::Return);
        QVERIFY(!draft.preview().contains("round.py"));
        for (auto& item : draft.items) {
            QVERIFY(!item.included);
            item.included = true;
        }
        const auto text = draft.preview();
        for (const auto& word : {"round totals", "round.py", "Line 6", "when to round?", "gap A"}) QVERIFY2(text.contains(word), word);
        for (const auto& word : {"private", "other.py", "unknown.py", "declined.py", "unrelated", "secret", "settled", "gap B"}) QVERIFY2(!text.contains(word), word);
        report.tree = "new";
        auto stale = je::gapDraft(team, 0, &report, work);
        for (auto& item : stale.items) item.included = true;
        QVERIFY(!stale.preview().contains("round.py"));
        auto other = je::gapDraft(team, 1, &report, work);
        QCOMPARE(other.source, 11);
        for (auto& item : other.items) item.included = true;
        QVERIFY(other.preview().contains("gap B") && !other.preview().contains("gap A"));
        team.selected.remove(0);
        QVERIFY(je::gapDraft(team, 0, &report, work).empty());
    }

    void returnsDistinguishSourcesAndRespectReviewOnlyScope() {
        je::HandoffTeam team;
        using Kind = je::HandoffItem::Kind;
        team.source.items = {{Kind::Criterion, "Pricing", "Verify totals"},
                             {Kind::Scope, "All", "src/"}, {Kind::Scope, "Cart", "src/cart/"}};
        QVERIFY(team.add("A", je::PartRole::Fix) && team.add("B", je::PartRole::Fix));
        QVERIFY(team.assign(0, 1, true) && team.assign(1, 2, true) && team.assign(1, 0, true));
        const auto candidates = je::reviewAssignments(team);
        QVERIFY(!candidates.isEmpty());
        QVERIFY(team.agree(candidates.first(), je::ScopeChoice::LeftEdits));
        team.posted(1, 10);
        je::IntegrationReport report;
        report.tree = "now";
        report.roots[0].path = "/private/left";
        report.roots[1].path = "/private/right";
        for (int side : {0, 1}) {
            report.items.append({.path = "src/cart/price.py", .source = report.roots.at(side).path,
                                 .baseStart = 2, .baseCount = 1, .status = je::IntegrationStatus::Different});
            team.checks[0].links.append(je::changeRef(report, report.items.last()));
        }
        team.checks[0].owner = 1;
        team.checks[0].integration = true;
        const je::RemainingWork work{"now", {{0, {"missing"}}}, {}};
        auto draft = je::gapDraft(team, 1, &report, work);
        QVERIFY(!draft.goal.contains("Please fix"));
        QStringList choices;
        for (const auto& item : draft.items) {
            if (item.body.contains("price.py")) choices.append(item.text());
        }
        QCOMPARE(choices.size(), 2);
        QVERIFY(choices.first() != choices.last());
        QVERIFY(!choices.join(' ').contains("private"));
        team.parts[1].role = je::PartRole::Review;
        const auto review = je::gapDraft(team, 1, &report, work);
        QVERIFY(review.goal.contains("without editing"));
    }

    void returnShowsActualFailedStepsOnlyOnTheCurrentTree() {
        je::HandoffTeam team;
        team.source.items.append({je::HandoffItem::Kind::Criterion, "Cache", "Clear cache"});
        QVERIFY(team.add("A", je::PartRole::Fix) && team.assign(0, 0, true));
        team.parts[0].receipt = 10;
        team.checks[0].owner = 0;
        team.checks[0].orders = {{1, 5}};
        je::SequenceTrial trial;
        trial.session = 5;
        trial.tree = "current";
        trial.origin = "private notes";
        using Outcome = je::CaseOutcome;
        trial.plan = {{"test_ok.py::test_pass", "failed.py::test_case"}, 1};
        trial.processComplete = true;
        trial.sequence.issue = je::SequenceIssue::None;
        trial.sequence.requested = trial.plan.nodes;
        trial.sequence.steps = {{"test_ok.py::test_pass", 1, 0, 0, 0, 0, Outcome::Passed, Outcome::Passed, Outcome::Passed},
                                {"failed.py::test_case", 1, 1, 1, 1, 1, Outcome::Failed, Outcome::Unknown, Outcome::Passed}};
        QCOMPARE(trial.status(), je::TrialStatus::FailedTarget);
        je::RemainingWork work{"current", {{0, {"retry"}}}, {{5, trial}}};
        auto draft = je::gapDraft(team, 0, nullptr, work);
        QVERIFY(!draft.preview().contains("failed.py"));
        for (auto& item : draft.items) item.included = true;
        const auto text = draft.preview();
        QVERIFY2(text.contains("Step 2") && text.contains("failed.py::test_case") && text.contains("setup", Qt::CaseInsensitive), qPrintable(text));
        QVERIFY(!text.contains("pass") && !text.contains("private"));
        QCOMPARE(draft.items.last().sequenceSession, 5);
        team.checks[0].orders[0].previous = 5;
        team.source.items[0].sequenceSession = 1;
        team.source.items[0].body = "private trial from the previous owner";
        auto reassigned = je::gapDraft(team, 0, nullptr, work);
        for (auto& item : reassigned.items) item.included = true;
        QVERIFY(!reassigned.preview().contains("failed.py") && !reassigned.preview().contains("private"));
        team.checks[0].orders[0].previous = 0;
        work.tree = "later";
        auto stale = je::gapDraft(team, 0, nullptr, work);
        for (auto& item : stale.items) item.included = true;
        QVERIFY(!stale.preview().contains("failed.py"));
    }

    void diamondRetainsBothReasons() {
        je::HandoffTeam team;
        team.source.items.append({je::HandoffItem::Kind::Criterion, "Limit", "100"});
        for (const auto& label : {"A", "B", "C", "D", "E"}) {
            QVERIFY(team.add(label, je::PartRole::Fix));
        }
        team.assign(0, 0, true);
        QVERIFY(team.waitFor(1, 0, true));
        QVERIFY(team.waitFor(2, 0, true));
        QVERIFY(team.waitFor(3, 1, true));
        QVERIFY(team.waitFor(3, 2, true));
        const auto impact = je::impactOf(team, 0);
        QCOMPARE(impact.size(), 4);
        QCOMPARE(impact.value(3).size(), 2);
        QVERIFY(!impact.contains(4));
        QVERIFY(team.waitFor(3, 1, false));
        QCOMPARE(je::impactOf(team, 0).value(3).size(), 1);
        QVERIFY(je::impactOf(team, -1).isEmpty());
    }

    void replaceOnlyOneKnownRangeAfterADestinationSave() {
        je::IntegrationReport report;
        report.leftTree = "left";
        report.rightTree = "right";
        report.base = "ancestor";
        report.destination = "integration";
        report.tree = "initial";
        report.roots[0].path = "A";
        report.roots[1].path = "B";
        report.roots[2].path = report.destination;
        report.items = {{.path = "refund.py", .source = "A", .baseStart = 2, .baseCount = 1, .targetStart = 3,
                         .targetCount = 1, .status = je::IntegrationStatus::Missing, .sourceBlob = "source", .sourceMode = "100644",
                         .destinationBlob = "initial", .destinationMode = "100644"}};
        const auto old = je::changeRef(report, report.items.first());
        QCOMPARE(je::replacementRange(report, old), -1);
        report.tree = "new";
        auto& item = report.items.first();
        item.targetStart = 6;
        item.targetCount = 2;
        item.destinationBlob = "saved";
        item.status = je::IntegrationStatus::Same;
        report.items.prepend({.path = "other.py", .source = "B"});
        QCOMPARE(je::matchingChange(report, old), -1);
        QVERIFY(!je::satisfiesChanges(report, {old}));
        QCOMPARE(je::replacementRange(report, old), 1);
        const auto changed = [&](auto modify) {
            auto copy = report;
            modify(copy);
            return je::replacementRange(copy, old);
        };
        QCOMPARE(changed([](auto& v) { v.items.append(v.items.last()); }), -1);
        QCOMPARE(changed([](auto& v) { v.items.last().status = je::IntegrationStatus::Unknown; }), -1);
        QCOMPARE(changed([](auto& v) { v.items.last().baseStart++; }), -1);
        QCOMPARE(changed([](auto& v) { v.items.last().targetStart = -1; }), -1);
        QCOMPARE(changed([](auto& v) { v.items.last().sourceBlob = "other"; }), -1);
        QCOMPARE(changed([](auto& v) { v.items.last().destinationMode = "100755"; }), -1);
        QCOMPARE(changed([](auto& v) { v.items.last().destinationBlob.clear(); }), -1);
        QCOMPARE(changed([](auto& v) { v.base = "other"; }), -1);
        QCOMPARE(changed([](auto& v) { v.rightTree = "new"; }), -1);
        QCOMPARE(changed([](auto& v) { v.roots[0].head = "new"; }), -1);
        QCOMPARE(changed([](auto& v) { v.roots[2].branch = "new"; }), -1);
        QCOMPARE(changed([](auto& v) { v.destination = "other"; }), -1);
    }

    void changedLinksDistinguishMissingVersionsFromOpenDecisions() {
        je::IntegrationReport report;
        report.tree = "saved";
        report.items = {{.path = "a.py", .source = "A", .baseStart = 3, .status = je::IntegrationStatus::Same},
                        {.path = "a.py", .source = "A", .baseStart = 9, .status = je::IntegrationStatus::Missing}};
        const auto confirmed = je::changeRef(report, report.items.first());
        const auto open = je::changeRef(report, report.items.last());
        const QList<je::ChangeRef> both{open, confirmed};
        QVERIFY(je::outdatedLinks(report, both).isEmpty());
        QVERIFY(!je::satisfiesChanges(report, both));
        report.items.append(report.items.first());
        QCOMPARE(je::outdatedLinks(report, both), QList<je::ChangeRef>{confirmed});
        report.items.removeLast();
        report.items.swapItemsAt(0, 1);
        QVERIFY(je::outdatedLinks(report, both).isEmpty());
        report.items.first().destinationBlob = "changed";
        QCOMPARE(je::outdatedLinks(report, both), QList<je::ChangeRef>{open});
        report.tree = "next";
        QCOMPARE(je::outdatedLinks(report, both), both);
        QVERIFY(je::outdatedLinks(report, {}).isEmpty());
    }

    void linksFollowContentNotIndex() {
        je::IntegrationReport report;
        report.tree = "dest";
        report.leftTree = "left";
        report.rightTree = "right";
        report.items = {{.path = "a.py", .source = "A", .status = je::IntegrationStatus::Same},
                        {.path = "b.py", .source = "B", .status = je::IntegrationStatus::Missing}};
        const auto link = je::changeRef(report, report.items.first());
        report.items.swapItemsAt(0, 1);
        QCOMPARE(je::matchingChange(report, link), 1);
        QVERIFY(je::satisfiesChanges(report, {link}));
        QVERIFY(!je::satisfiesChanges(report, {}));
        const auto other = je::changeRef(report, report.items.first());
        QVERIFY(!je::satisfiesChanges(report, {link, other}));
        report.items[1].sourceMode = "100755";
        QVERIFY(!je::satisfiesChanges(report, {link}));
        report.items[1].sourceMode.clear();
        report.leftTree = "new";
        QCOMPARE(je::matchingChange(report, link), -1);
        report.leftTree = "left";
        report.items.append(report.items.last());
        QVERIFY(!je::satisfiesChanges(report, {link}));
    }

    void clarificationTracksEachRecipient() {
        je::Clarification question;
        question.revise("clarify", "100", {0, 1});
        QVERIFY(question.waiting(0, 2));
        question.delivered(0, 2, 3);
        QVERIFY(!question.waiting(0, 2));
        QVERIFY(question.waiting(0, 4));
        QVERIFY(question.waiting(1, 1));
        question.revise("clarify", "100", {0, 1});
        QVERIFY(!question.waiting(0, 2));
        question.revise("clarify", "200", {0, 1});
        QVERIFY(question.waiting(0, 2));
        QCOMPARE(question.delivery.value(0).receipt, 3);
    }
};

QTEST_GUILESS_MAIN(TestHandoffImpact)
#include "test_handoff_impact.moc"
