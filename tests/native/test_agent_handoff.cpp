// 交給代理的問題清單 / The list of problems for an agent.

#include "core/AgentHandoff.h"
#include "core/HandoffTeam.h"
#include "core/PytestResults.h"
#include "core/ReviewComments.h"

#include <QtTest>

class TestAgentHandoff : public QObject {
    Q_OBJECT

private slots:
    void oneReviewerCannotVoteFromTwoAssignments() {
        je::HandoffTeam team;
        team.source.items.append({je::HandoffItem::Kind::Criterion, "expected", "refund"});
        QVERIFY(team.addReviewers(0));
        je::HandoffHistory history;
        history.record({.terminal = "First", .agentId = "A"});
        history.record({.terminal = "Second", .agentId = "A"});
        for (int i = 0; i < 2; ++i) {
            team.posted(i, i + 1);
            team.vote(i, 0, je::Opinion::Agree, "tree", "ok");
        }
        QVERIFY(!team.resolve(0, je::Resolution::Adopt, "tree", "two agents", history));
        history.entry(2)->agentId = "B";
        QVERIFY(team.resolve(0, je::Resolution::Adopt, "tree", "two agents", history));
        history.entry(2)->terminal = "First";
        QVERIFY(!team.resolved(0, "tree", history));
    }

    void endedPlanAndExcessPinsCannotReviveAReceipt() {
        je::HandoffTeam team;
        je::HandoffDraft seed;
        seed.items = {{je::HandoffItem::Kind::Criterion, "Limit", "Cap"}};
        QVERIFY(team.begin(seed));
        QVERIFY(team.add("One", je::PartRole::Fix));
        QVERIFY(team.assign(0, 0, true));
        team.posted(0, 1);
        const auto abandoned = team.transfer(0, "Mine", je::PartRole::Self, true, {});
        team.finish();
        QVERIFY(team.begin(seed));
        QVERIFY(team.add("One", je::PartRole::Fix));
        QVERIFY(team.assign(0, 0, true));
        team.posted(0, 1);
        QCOMPARE(team.reassign(abandoned, {}), -1);
        je::HandoffHistory history;
        for (int n = 0; n < 30; ++n) {
            history.recordAndReconcile({}, {1, 2, 3, 4, 5, 6, 7, 8});
            QVERIFY(history.retained().size() <= 10);
        }
        QVERIFY(!history.pinned(6));
        QVERIFY(!history.find(6));
        history.reconcile({});
        history.reconcile({1, 2, 3, 4, 5});
        QVERIFY(!history.pinned(1));
        QVERIFY(!history.rememberReview(1, "tree", QDateTime::currentDateTime()));
        QCOMPARE(history.retained().size(), 5);
    }

    void partialTransferReopensOnlyTheAffectedWork() {
        using Kind = je::HandoffItem::Kind;
        je::HandoffTeam team;
        team.source.items = {{Kind::Failure, "price", {}, 0, "a::price"}, {Kind::Criterion, "price", "price", 0, "a::price"},
                             {Kind::Failure, "tax", {}, 0, "a::tax"}, {Kind::Criterion, "tax", "tax", 0, "a::tax"},
                             {Kind::Comment, "tax note", {}, 17}, {Kind::Criterion, "note", "note", 17},
                             {Kind::Criterion, "follow", "follow"}, {Kind::Criterion, "other", "other"}};
        for (const auto& name : {"Price", "Downstream", "Independent"}) QVERIFY(team.add(name, je::PartRole::Fix));
        for (int row : {1, 3, 5}) QVERIFY(team.assign(0, row, true));
        QVERIFY(team.assign(1, 6, true));
        QVERIFY(team.assign(2, 7, true));
        QVERIFY(team.waitFor(1, 0, true));
        je::HandoffHistory history;
        for (int i = 0; i < 3; ++i) {
            auto draft = team.draft(i);
            history.record({.comments = draft.commentIds(), .criteria = draft.criteria(), .hasTests = !draft.testIds().isEmpty()});
            auto* receipt = history.entry(i + 1);
            receipt->inspected.tree = "v";
            receipt->inspected.unseen = 0;
            receipt->decide(je::HandoffDecision::Accepted, "v", 0, {0});
            team.posted(i, i + 1);
        }
        for (int row : {1, 3, 6, 7}) team.checks[row].orders.append({4, 6});
        const auto move = team.transfer(0, "Tax", je::PartRole::Self, false, {3, 5});
        QCOMPARE(team.reassign(move, {3, 5}), 3);
        QVERIFY(history.find(1)->acceptedFor("v", 0));
        const auto restart = team.restartEvidence(0, 3, history, 12);
        QCOMPARE(restart.value(1), QStringList{"a::price"});
        QVERIFY(!restart.contains(3));
        const auto& original = *history.find(1);
        QCOMPARE(original.comments, QList<int>{17});
        QCOMPARE(original.criteria.size(), 3);
        QVERIFY(original.activeComments().isEmpty());
        QVERIFY(original.activeCriterion(0));
        QVERIFY(!original.activeCriterion(1));
        QVERIFY(!original.activeCriterion(2));
        QVERIFY(original.needsTests());
        QVERIFY(!original.acceptedFor("v", 0));
        QVERIFY(!history.find(2)->acceptedFor("v", 0));
        QVERIFY(history.find(3)->acceptedFor("v", 0));
        for (int row : {1, 3, 6}) {
            const auto order = team.checks.value(row).orders.first();
            QCOMPARE(order.after, 0);
            QCOMPARE(order.previous, 12);
        }
        QCOMPARE(team.checks.value(7).orders.first().after, 6);
        history.entry(1)->decide(je::HandoffDecision::Accepted, "v", 1, {0});
        QVERIFY(original.acceptedFor("v", 1));
        QVERIFY(!original.activeCriterion(1));
    }

    void expiredPinnedCheckpointInvalidatesAcceptance() {
        je::HandoffHistory history;
        const je::Checkpoint point{.tree = "prior"};
        history.record({.point = point});
        auto* receipt = history.entry(1);
        receipt->inspected.tree = "saved";
        receipt->inspected.unseen = 0;
        receipt->decide(je::HandoffDecision::Accepted, "saved", 0, {});
        for (int i = 0; i < 6; ++i) history.recordAndReconcile({}, {1});
        QVERIFY(history.pinned(1));
        QVERIFY(history.find(1)->acceptedFor("saved", 0));
        je::HandoffTeam team;
        QVERIFY(team.add("First", je::PartRole::Fix));
        QVERIFY(team.add("Wait", je::PartRole::Test));
        QVERIFY(team.waitFor(1, 0, true));
        team.posted(0, 1);
        team.parts[0].confirmed = "saved";
        QVERIFY(team.blockers(1, history, "saved").isEmpty());
        QVERIFY(!history.checkSources({point}));
        QVERIFY(history.checkSources({}));
        QVERIFY(history.find(1)->missingPoint);
        QCOMPARE(team.blockers(1, history, "saved"), QStringList{"First"});
        QVERIFY(!history.find(1)->acceptedFor("saved", 0));
        QVERIFY(!history.checkSources({}));
        QVERIFY(history.find(1)->point.has_value());
    }

    void reassignmentIsVersionedAndPreservesIndependentWork() {
        using Kind = je::HandoffItem::Kind;
        je::HandoffTeam team;
        team.source.items = {{Kind::Comment, "why", "check", 7}, {Kind::Criterion, "expect", "first", 7},
                             {Kind::Criterion, "expect", "second", 7}, {Kind::Scope, "path", "app/"},
                             {Kind::Failure, "failed", "trace", 0, "file::test"}, {Kind::Criterion, "test", "pass", 0, "file::test"}};
        for (const auto& name : {"One", "Downstream", "Independent"}) {
            QVERIFY(team.add(name, je::PartRole::Fix));
        }
        for (const int row : {1, 2, 3, 5}) {
            team.assign(0, row, true);
        }
        team.posted(0, 11);
        team.waitFor(1, 0, true);
        for (auto& part : team.parts) {
            part.confirmed = "tree";
        }
        team.checks[1].owner = 0;
        team.questions.append({.question = "scope?", .answer = "yes", .rows = {1}});
        team.questions.first().delivered(0, 11, 14);
        const auto transfer = team.transfer(0, "Mine", je::PartRole::Self, false, {1, 5});
        auto preview = team;
        QCOMPARE(preview.reassign(transfer, {1, 5}), 3);
        QCOMPARE(preview.draft(3).commentIds(), QList<int>{7});
        QCOMPARE(preview.draft(3).testIds(), QStringList{"file::test"});
        QCOMPARE(preview.draft(3).scope(), QStringList{"app/"});
        QCOMPARE(preview.draft(0).commentIds(), QList<int>{7});
        QVERIFY(preview.draft(0).testIds().isEmpty());
        QVERIFY(preview.parts.at(1).confirmed.isEmpty());
        QCOMPARE(preview.parts.at(2).confirmed, QString("tree"));
        QCOMPARE(preview.prerequisites(1), QSet<int>({0, 3}));
        QVERIFY(preview.questions.first().waiting(3, 0));
        QCOMPARE(preview.checks.value(1).owner, 3);
        QCOMPARE(team.owners(1), QList<int>{0});
        QCOMPARE(team.reassign(transfer, {5}), -1);
        team.changed();
        QCOMPARE(team.reassign(transfer, {1, 5}), -1);
    }

    void fullPlanOnlyAllowsWholeReplacement() {
        using Kind = je::HandoffItem::Kind;
        je::HandoffTeam team;
        team.source.items = {{Kind::Criterion, "Rule", "No change"}, {Kind::Criterion, "Rule", "No cost"}};
        QVERIFY(team.addReviewers(0));
        QVERIFY(team.assign(0, 1, true));
        for (int i = 2; i < 5; ++i) {
            QVERIFY(team.add(QString::number(i), je::PartRole::Fix));
        }
        je::HandoffHistory history;
        history.record({.terminal = "T1", .agentId = "A"});
        history.record({.terminal = "T2", .agentId = "B"});
        for (int i = 0; i < 2; ++i) {
            team.posted(i, i + 1);
            team.vote(i, 0, je::Opinion::Agree, "tree", "yes");
        }
        QVERIFY(team.resolve(0, je::Resolution::Adopt, "tree", "ok", history));
        const auto split = team.transfer(0, "next", je::PartRole::Review, false, {0});
        QCOMPARE(team.reassign(split, {0, 1}), -1);
        const auto whole = team.transfer(0, "next", je::PartRole::Review, true, {});
        QCOMPARE(team.reassign(whole, {}), 0);
        QCOMPARE(team.parts.size(), 5);
        QVERIFY(!team.parts.at(0).receipt);
        QVERIFY(team.parts.at(0).votes.isEmpty());
        QVERIFY(!team.resolved(0, "tree", history));
        QVERIFY(!team.canAssign(0, "T2", "C", history));
        QVERIFY(!team.canAssign(0, "T3", "B", history));
        QVERIFY(team.canAssign(0, "T3", "C", history));
        history.record({.terminal = "T3", .agentId = "C"});
        team.posted(0, 3);
        history.entry(1)->decide(je::HandoffDecision::Accepted, "tree", 1, {0});
        QCOMPARE(team.consensus(0, "tree", history), je::ReviewState::Waiting);
        QVERIFY(!team.resolved(0, "tree", history));
        QCOMPARE(team.reassign(whole, {}), -1);
    }

    void planRetainsOnlyCurrentReceipts() {
        je::HandoffHistory history;
        const QList<int> assignments{1, 2, 3, 4, 5};
        for (int n = 1; n <= 5; ++n) {
            history.record({.terminal = QString::number(n), .hasTests = true});
        }
        QVERIFY(history.reconcile(assignments).isEmpty());
        QCOMPARE(history.nextDeparture(), 1);
        QVERIFY(history.pinned(1));
        for (int n = 6; n <= 35; ++n) {
            const auto released = history.recordAndReconcile({.source = n - 1}, assignments);
            QCOMPARE(released, n <= 10 ? QList<int>() : QList<int>{n - 5});
            QCOMPARE(history.recent().first().number, n);
            QCOMPARE(history.recent().last().number, n - 4);
            QCOMPARE(history.retained().size(), std::min(n, 10));
        }
        QVERIFY(history.find(1) && history.find(1)->hasTests);
        QVERIFY(!history.find(30));
        QVERIFY(history.rememberReview(1, "saved", QDateTime::currentDateTime()));
        QVERIFY(history.select(1));
        QCOMPARE(history.current()->confirmedTree, QString("saved"));
        QCOMPARE(history.reconcile({1, 1}), QList<int>({2, 3, 4, 5}));
        QVERIFY(history.reconcile({1}).isEmpty());
        QCOMPARE(history.reconcile({}), QList<int>{1});
        QCOMPARE(history.current()->number, 35);
        QCOMPARE(history.retained().size(), 5);
        QVERIFY(!history.select(1));
        QVERIFY(!history.pinned(1));
    }

    void replacingPinnedReceiptReleasesCurrentAndRecentOnce() {
        je::HandoffHistory history;
        history.record({});
        for (int n = 0; n < je::HandoffHistory::kCapacity; ++n) {
            history.recordAndReconcile({}, {1});
        }
        QCOMPARE(history.releasedBy({}, true), QList<int>({1, 2}));
        QCOMPARE(history.recordAndReconcile({.source = 1}, {1}, 0), QList<int>({1, 2}));
        QVERIFY(history.pinned(7));
        QVERIFY(!history.find(1));
        QVERIFY(history.reconcile({7, 7, 999}).isEmpty());
        QVERIFY(!history.pinned(999));
        QVERIFY(history.reconcile({}).isEmpty());
        QVERIFY(history.find(7));
    }

    void splitKeepsLinksAndIndependentReviewsSeparate() {
        using Kind = je::HandoffItem::Kind;
        je::HandoffDraft seed;
        seed.items = {{Kind::Comment, "comment", "reviewer notes", 4},
                      {Kind::Criterion, "expected", "refund cap", 4},
                      {Kind::Scope, "paths", "src/"}};
        je::HandoffTeam team;
        QVERIFY(team.begin(seed));
        QVERIFY(team.add("A", je::PartRole::Fix));
        QVERIFY(team.add("B", je::PartRole::Test));
        QVERIFY(team.assign(0, 1, true));
        QVERIFY(team.draft(0).includes(Kind::Comment));
        QVERIFY(team.assign(1, 1, true));
        QCOMPARE(team.owners(0).size(), 2);
        QVERIFY(team.assign(1, 0, false));
        QVERIFY(team.missingLink(1, 1));
        team.manual(1, 1);
        QVERIFY(!team.missingLink(1, 1));
        QCOMPARE(team.draft(1).criteria().first().commentId, 0);
        QVERIFY(team.addReviewers(1));
        QCOMPARE(team.draft(2).preview(), team.draft(3).preview());
        QVERIFY(!team.draft(3).preview().contains("reviewer notes"));
        QVERIFY(team.draft(3).preview().contains("refund cap"));
        QVERIFY(!team.addReviewers(1));
        QVERIFY(team.waitFor(0, 1, true));
        QVERIFY(team.waitFor(1, 2, true));
        QVERIFY(!team.waitFor(2, 0, true));
        QVERIFY(!team.waitFor(2, 2, true));
        je::HandoffHistory history;
        auto& reviewer = team.parts[2];
        history.record({});
        reviewer.receipt = 1;
        reviewer.confirmed = "a";
        QVERIFY(team.blockers(1, history, "a").isEmpty());
        QCOMPARE(team.blockers(1, history, "b"), QStringList{"Reviewer 1"});
        for (int n = 0; n < je::HandoffHistory::kCapacity; ++n) {
            history.record({});
        }
        QVERIFY(!team.blockers(1, history, "a").isEmpty());
    }

    void splitRejectsStaleSourcesAndConflictingDecisions() {
        je::HandoffTeam team;
        je::HandoffDraft draft;
        draft.items.append({je::HandoffItem::Kind::DebugStop, "stop", "private"});
        QVERIFY(!team.begin(draft));
        draft.items = {{je::HandoffItem::Kind::Criterion, "expected", "cap"}};
        QVERIFY(team.begin(draft));
        QVERIFY(team.addReviewers(0));
        je::HandoffHistory history;
        for (int i = 0; i < 2; ++i) {
            history.record({});
            team.parts[i].receipt = i + 1;
            team.vote(i, 0, i == 0 ? je::Opinion::Agree : je::Opinion::Revise, "a", "why");
        }
        QCOMPARE(team.consensus(0, "a", history), je::ReviewState::Disagree);
        QCOMPARE(team.consensus(0, "b", history), je::ReviewState::DifferentVersions);
        QVERIFY(!team.resolve(0, je::Resolution::Adopt, "a", " ", history));
        QVERIFY(team.resolve(0, je::Resolution::Adopt, "a", "confirmed", history));
        QVERIFY(team.resolved(0, "a", history));
        team.vote(0, 0, je::Opinion::Revise, "a", "changed");
        QVERIFY(!team.resolved(0, "a", history));
        QCOMPARE(team.decisions.value(0).last().reason, QString("confirmed"));
    }

    void plansStayWithTheSelectedVersion() {
        je::HandoffHistory history;
        history.record({.scope = {"src/", "!src/price.py"}});
        history.record({.source = 1});
        history.record({.source = 1});
        QVERIFY(history.rememberReview(1, "observed", QDateTime::currentDateTime()));
        QCOMPARE(history.find(1)->confirmedTree, QString("observed"));
        QVERIFY(history.current()->confirmedTree.isEmpty());
        QVERIFY(!history.rememberReview(7, "wrong", QDateTime::currentDateTime()));
        QCOMPARE(history.children(1), QList<int>({3, 2}));
        const auto overlaps = je::scopeIntersections(history.find(1)->scope, {"src/price.py", "src2/", "docs/"});
        QCOMPARE(overlaps, QStringList{"src/price.py"});
        QVERIFY(je::validScopePath("!src/price.py"));
        QVERIFY(!je::validScopePath("../sibling/"));
        QVERIFY(!je::validScopePath("C:/other.py"));
        QVERIFY(!je::validScopePath("!"));
    }

    void acceptanceIsBoundToItsEvidence() {
        je::HandoffReceipt item;
        item.inspected = {"tree", 0, 0, 0};
        item.decide(je::HandoffDecision::Accepted, "tree", 2, {});
        QVERIFY(item.acceptedFor("tree", 2));
        QVERIFY(!item.acceptedFor("other", 2));
        QVERIFY(!item.acceptedFor("tree", 3));
        item.inspected.reconsider = 1;
        QVERIFY(!item.acceptedFor("tree", 2));
        item.decide(je::HandoffDecision::Accepted, "tree", 2, {});
        QVERIFY(item.acceptedFor("tree", 2));
        item.inspected.outside = 2;
        QVERIFY(!item.acceptedFor("tree", 2));
        item.inspected.outside = 0;
        item.inspected.unseen = 1;
        QVERIFY(!item.acceptedFor("tree", 2));
        item.decide(je::HandoffDecision::Revise, "tree", 2, {});
        QVERIFY(!item.acceptedFor("tree", 2));
        je::HandoffDraft draft;
        draft.items.append({je::HandoffItem::Kind::Criterion, "Manual", "No crash"});
        draft.items.append({je::HandoffItem::Kind::Scope, "Allowed", "src/"});
        QCOMPARE(draft.scope(), QStringList{"src/"});
        QCOMPARE(draft.criteria().size(), 1);
        draft.items.first().included = false;
        QVERIFY(draft.criteria().isEmpty());
        QVERIFY(!draft.preview().contains("No crash"));
    }

    void separateReceiptsForTheSameTerminalAndTree() {
        je::HandoffHistory history;
        QVERIFY(!history.current());
        je::HandoffReceipt receipt;
        receipt.terminal = "terminal";
        receipt.point = je::Checkpoint{.tree = "same"};
        receipt.comments = {3, 6};
        QCOMPARE(history.record(receipt), 0);
        receipt.comments = {6};
        receipt.source = 1;
        QCOMPARE(history.record(receipt), 0);
        QCOMPARE(history.current()->number, 2);
        QCOMPARE(history.current()->source, 1);
        QVERIFY(history.select(1));
        QCOMPARE(history.current()->comments, QList<int>({3, 6}));
        for (int i = 3; i <= 5; ++i) {
            QCOMPARE(history.record(receipt), 0);
        }
        QVERIFY(history.select(1));
        QCOMPARE(history.record(receipt), 1);
        QVERIFY(!history.select(1));
        QCOMPARE(history.current()->number, 6);
        QCOMPARE(history.recent().size(), 5);
        QVERIFY(history.select(2));
        QVERIFY(!history.find(history.current()->source));
    }

    void returnDraftKeepsOnlyOpenCommentsAndFailedCases() {
        je::HandoffDraft draft;
        draft.purpose = je::HandoffPurpose::Return;
        draft.source = 4;
        draft.addComment({.id = 1, .handled = true});
        draft.addComment({.id = 2, .path = "limits.py", .text = "Still broken", .source = "PR"});
        je::TestCaseResult test;
        test.nodeId = "limits.py::test_edge[1]";
        test.outcome = je::TestCaseResult::Outcome::Skipped;
        draft.addRetestFailure(test);
        test.outcome = je::TestCaseResult::Outcome::Failed;
        test.nodeId = "limits.py::test_edge[2]";
        draft.addRetestFailure(test);
        draft.addRetestFailure(test);
        QVERIFY(!draft.addFailure(9, test));
        QCOMPARE(draft.commentIds(), QList<int>{2});
        QCOMPARE(draft.testIds(), QStringList{test.nodeId});
        QVERIFY(draft.preview().contains(je::othersWroteThis()));
        QVERIFY(!draft.preview().contains("[1]"));
        draft.clear();
        QCOMPARE(draft.source, 0);
        QCOMPARE(draft.purpose, je::HandoffPurpose::Work);
    }

    void selectedItemsDriveBothPreviewAndRetest() {
        je::HandoffDraft draft;
        draft.goal = "Keep the API";
        je::TestCaseResult test;
        test.outcome = je::TestCaseResult::Outcome::Failed;
        test.nodeId = "a.py::test_sum[零]";
        test.details = "unnecessary trace";
        draft.addFailure(17, test);
        draft.addFailure(17, test);
        test.nodeId = "b.py::test_sum[零]";
        draft.addFailure(17, test);
        draft.items[0].body = "Expected 0";
        draft.items[1].included = false;
        je::ReviewComment comment{.id = 2, .path = "a.py", .line = 5, .text = "Check overflow", .source = "pr"};
        draft.addComment(comment);
        draft.addComment(comment);
        QCOMPARE(draft.items.size(), 3);
        const auto preview = draft.preview();
        QVERIFY(preview.startsWith("Keep the API"));
        QVERIFY(preview.contains("a.py::test_sum[零]"));
        QVERIFY(preview.contains("Expected 0"));
        QVERIFY(!preview.contains("unnecessary trace"));
        QVERIFY(!preview.contains("b.py"));
        QVERIFY(preview.contains(je::othersWroteThis()));
        QVERIFY(preview.contains("Check overflow"));
        QCOMPARE(draft.testIds(), QStringList{"a.py::test_sum[零]"});
        QCOMPARE(draft.commentIds(), QList<int>{2});
        draft.items.last().included = false;
        QVERIFY(!draft.preview().contains(je::othersWroteThis()));
        draft.clear();
        QVERIFY(draft.preview().isEmpty());
        QVERIFY(draft.items.isEmpty());
        QCOMPARE(draft.session, 0);
    }

    void differentRunsCannotShareRerunTargets() {
        je::HandoffDraft draft;
        je::TestCaseResult test;
        test.outcome = je::TestCaseResult::Outcome::Error;
        test.nodeId = "a.py::test_a";
        QVERIFY(draft.addFailure(2, test));
        QVERIFY(!draft.addFailure(3, test));
        QCOMPARE(draft.session, 2);
        draft.goal = QString(40, u'中');
        QVERIFY(!draft.exceedsLimit(100).isEmpty());
        QVERIFY(draft.exceedsLimit(4096).isEmpty());
    }

    void previewUsesTerminalTextAndCountsThePasteMarkers() {
        je::HandoffDraft draft;
        draft.goal = QStringLiteral("one\r\ntwo\x1b[201~");
        QCOMPARE(draft.preview(), QStringLiteral("one\ntwo"));
        QVERIFY(draft.exceedsLimit(19).isEmpty());
        draft.addComment({.id = 7, .path = "sum.py", .line = 2, .text = "零"});
        QCOMPARE(draft.exceedsLimit(19), QStringLiteral("#7 sum.py:2"));
    }

    void problemsAreSortedAndLimited() {
        const auto problem = [](int line, je::DiagnosticSeverity severity, const QString& message, const QString& code = {}) {
            je::Diagnostic diagnostic;
            diagnostic.range.start = {line, 4};
            diagnostic.severity = severity;
            diagnostic.message = message;
            diagnostic.source = "ty";
            diagnostic.code = code;
            return diagnostic;
        };
#ifdef Q_OS_WIN
        const QString root = "C:/p";
#else
        const QString root = "/p";
#endif
        je::ProblemsByFile problems;
        problems.insert(root + "/src/b.py", {problem(0, je::DiagnosticSeverity::Hint, "Unused")});
        problems.insert(root + "/src/a.py", {problem(9, je::DiagnosticSeverity::Warning, "Two\n  lines"), problem(2, je::DiagnosticSeverity::Error, "No such name", "unresolved-reference")});
        const QString all = "src/a.py:3:5 error: No such name [ty unresolved-reference]\n"
                            "src/a.py:10:5 warning: Two lines [ty]\n"
                            "src/b.py:1:5 hint: Unused [ty]";
        QCOMPARE(je::problemsText(problems, root, 10), all);
        QCOMPARE(je::problemsText(problems, root, 1), QString("src/a.py:3:5 error: No such name [ty unresolved-reference]\n… and 2 more"));
        QCOMPARE(je::problemsText({}, root, 10), QString());
    }
};

QTEST_GUILESS_MAIN(TestAgentHandoff)
#include "test_agent_handoff.moc"
