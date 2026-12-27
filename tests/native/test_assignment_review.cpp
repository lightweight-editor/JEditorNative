#include "core/AssignmentReview.h"
#include "core/HandoffTeam.h"

#include <QtTest>

#include <algorithm>

namespace {
using namespace je;
using Item = HandoffItem::Kind;

HandoffTeam plan() {
    HandoffTeam team;
    team.source.items = {{Item::Scope, "Scope", "src/"}, {Item::Scope, "Scope", "src/cart/"},
                         {Item::Criterion, "Check", "cart"}};
    team.add("One", PartRole::Fix);
    team.add("Two", PartRole::Test);
    team.add("Three", PartRole::Review);
    for (int i = 0; i < 3; ++i) {
        team.assign(i, i ? 1 : 0, true);
        team.assign(i, 2, true);
    }
    return team;
}
}  // namespace

class TestAssignmentReview : public QObject {
    Q_OBJECT

private slots:
    void newRuleIsDraftOnlyAndSharedScopeAppearsOnce() {
        HandoffTeam team;
        team.source.items.append({Item::Criterion, "Check", "cart"});
        const auto original = team.source.preview();
        for (int i = 0; i < 3; ++i) {
            QVERIFY(team.add(QString::number(i), PartRole::Fix));
            QVERIFY(team.assign(i, 0, true));
            QCOMPARE(team.addScope(i, "src/"), 1);
        }
        QCOMPARE(team.source.preview(), original);
        QCOMPARE(team.addScope(0, "../elsewhere"), -1);
        team.posted(1, 2);
        QCOMPARE(team.addScope(1, "other/"), -1);
        const auto issues = pendingAssignments(team, {}, "tree");
        QCOMPARE(issues.first().kind, CollaborationKind::Scope);
        QCOMPARE(issues.first().affected.size(), 3);
        QCOMPARE(std::count_if(issues.cbegin(), issues.cend(), [](const auto& issue) {
            return issue.kind == CollaborationKind::Scope;
        }), 1);
    }

    void partialTransferKeepsReviewOnlyAndReopensScopeDelivery() {
        auto team = plan();
        team.source.items.append({Item::Criterion, "verify", "other"});
        team.assign(1, 3, true);
        QVERIFY(team.agree(reviewAssignments(team).first(), ScopeChoice::LeftEdits));
        team.posted(0, 1);
        team.posted(1, 2);
        QVERIFY(!team.scopePending(0));
        const auto change = team.transfer(1, "New", PartRole::Test, false, {2});
        QCOMPARE(team.reassign(change, {2}), 3);
        QCOMPARE(team.draft(3).scope(), QStringList{"!src/cart/"});
        QVERIFY(team.scopePending(0));
        QVERIFY(team.scopePending(1));
        QVERIFY(!team.scopePending(3));
        QVERIFY(team.deliverScope(0, 1, 4));
        QVERIFY(!team.scopePending(0));
    }

    void splittingTheFirstEditorPreservesWhichSideWaits() {
        for (const auto choice : {ScopeChoice::LeftFirst, ScopeChoice::RightFirst, ScopeChoice::LeftEdits, ScopeChoice::RightEdits}) {
            auto team = plan();
            team.source.items.append({Item::Criterion, "verify", "other"});
            QVERIFY(team.assign(0, 3, true));
            const auto issue = reviewAssignments(team).first();
            QVERIFY(team.agree(issue, choice));
            const auto original = team.agreements.first();
            team.posted(0, 1);
            team.posted(1, 2);
            const auto change = team.transfer(0, "New", PartRole::Fix, false, {2});
            QCOMPARE(team.reassign(change, {2}), 3);
            QCOMPARE(team.agreements.size(), 2);
            const auto& copy = team.agreements.last();
            QCOMPARE(copy.issue.left, 1);
            QCOMPARE(copy.issue.right, 3);
            QCOMPARE(copy.issue.leftRules, issue.rightRules);
            QCOMPARE(copy.issue.rightRules, issue.leftRules);
            QCOMPARE(copy.ordered(), original.ordered());
            QCOMPARE(copy.first(), original.first() == 0 ? 3 : 1);
            QCOMPARE(copy.second(), original.second() == 0 ? 3 : 1);
        }
    }

    void takingOverAReviewDoesNotPromoteItsNextAgentToEditor() {
        auto team = plan();
        QVERIFY(team.add("Fourth", PartRole::Review));
        QVERIFY(team.assign(3, 2, true));
        team.posted(2, 1);
        team.posted(3, 2);
        HandoffHistory history;
        history.record({.terminal = "first", .agentId = "first"});
        history.record({.terminal = "second", .agentId = "second"});
        const auto overlap = reviewAssignments(team).at(1);
        QVERIFY(team.agree(overlap, ScopeChoice::LeftEdits));
        QCOMPARE(team.reassign(team.transfer(2, "Self", PartRole::Self, true, {}), {}), 2);
        QVERIFY(team.checks.value(2).peers);
        QCOMPARE(reviewAssignments(team).at(1).kind, ScopeOverlap::ReviewOnly);
        QCOMPARE(team.reassign(team.transfer(2, "Next", PartRole::Fix, true, {}), {}), -1);
        QCOMPARE(team.reassign(team.transfer(2, "Next", PartRole::Review, true, {}), {}), 2);
        QCOMPARE(team.draft(2).scope(), QStringList{"!src/cart/"});
        QVERIFY(!team.canAssign(2, "another", "second", history));
        QVERIFY(team.canAssign(2, "another", "third", history));
        QVERIFY(!team.resolved(2, "same", history));
    }

    void reviewOnlyCannotBecomeAnEditorOnAnOverlappingSubdirectory() {
        auto team = plan();
        QVERIFY(team.add("Four", PartRole::Test));
        team.source.items.append({Item::Scope, "Scope", "src/cart/private/"});
        QVERIFY(team.assign(3, 3, true));
        const auto conflicts = reviewAssignments(team);
        QVERIFY(team.agree(conflicts.at(0), ScopeChoice::LeftEdits));
        const auto revision = team.revision();
        QVERIFY(team.agree(conflicts.at(0), ScopeChoice::LeftEdits));
        QCOMPARE(team.revision(), revision);
        QCOMPARE(conflicts.at(4).left, 1);
        QCOMPARE(conflicts.at(4).right, 3);
        QVERIFY(!team.agree(conflicts.at(4), ScopeChoice::LeftEdits));
        QVERIFY(!team.agree(conflicts.at(4), ScopeChoice::RightFirst));
        QVERIFY(team.agree(conflicts.at(4), ScopeChoice::RightEdits));
    }

    void oneSharedQuestionTracksEveryRouteAndRevision() {
        auto team = plan();
        team.waitFor(2, 0, true);
        team.waitFor(2, 1, true);
        je::HandoffHistory history;
        for (int part = 0; part < 3; ++part) {
            history.record({});
            team.posted(part, part + 1);
        }
        team.questions.append({.question = "Which price?", .rows = {0, 1, 2}});
        const auto questions = [&] {
            auto rows = pendingAssignments(team, history, "version");
            rows.removeIf([](const auto& row) { return row.action != CollaborationAction::Question; });
            return rows;
        };
        QCOMPARE(questions().size(), 1);
        QCOMPARE(questions().first().affected.keys(), QList<int>({0, 1, 2}));
        auto& item = team.questions.first();
        item.revise("Which price?", "Gross", {0, 1, 2});
        item.delivered(1, 2, 7);
        QCOMPARE(questions().first().affected.keys(), QList<int>({0, 2}));
        item.delivered(0, 1, 8);
        item.delivered(2, 3, 9);
        QVERIFY(questions().isEmpty());
        team.posted(1, 4);
        QCOMPARE(questions().first().affected.keys(), QList<int>{1});
        item.revise("Which price?", "Net", {0, 1, 2});
        QCOMPARE(questions().first().affected.size(), 3);
    }

    void signedRulesKeepTheirMeaningAtEachPath() {
        const auto issues = reviewAssignments({{{"src/", "!src/cart/auth.py", "!src/private/"}},
                                                {{"src/cart/", "!src/private/", "src2/"}}});
        QCOMPARE(issues.size(), 3);
        QCOMPARE(issues.at(0).path, QString("src/cart/"));
        QCOMPARE(issues.at(0).kind, ScopeOverlap::BothEdit);
        QCOMPARE(issues.at(1).path, QString("src/cart/auth.py"));
        QCOMPARE(issues.at(1).kind, ScopeOverlap::Protected);
        QVERIFY(!issues.at(1).leftWrites && issues.at(1).rightWrites);
        QCOMPARE(issues.at(1).leftRules, QStringList({"src/", "!src/cart/auth.py"}));
        QCOMPARE(issues.at(1).rightRules, QStringList{"src/cart/"});
        QCOMPARE(issues.at(2).kind, ScopeOverlap::BothProtected);
        QVERIFY(reviewAssignments({{{"src/file.py"}}, {{"src/file.py.bak", "src/file.py/"}}}).isEmpty());
        QVERIFY(reviewAssignments({{{"src/../"}}, {{"src/../"}}}).isEmpty());
    }

    void reviewAndUnspecifiedAreDistinct() {
        auto team = plan();
        team.add("No scope", PartRole::Fix);
        const auto issues = reviewAssignments(team);
        QCOMPARE(issues.size(), 6);
        QCOMPARE(issues.at(1).kind, ScopeOverlap::ReviewOnly);
        QCOMPARE(issues.at(2).kind, ScopeOverlap::Unspecified);
        QVERIFY(!team.agree(issues.at(1), ScopeChoice::RightEdits));
        QVERIFY(!team.agree(issues.at(2), ScopeChoice::LeftFirst));
        QVERIFY(team.agree(issues.at(0), ScopeChoice::LeftEdits));
        QCOMPARE(team.draft(0).scope(), QStringList{"src/"});
        QCOMPARE(team.draft(1).scope(), QStringList{"!src/cart/"});
        QVERIFY(team.draft(1).preview().contains("One"));
    }

    void orderingCannotIntroduceCycleOrChangePostedScope() {
        auto team = plan();
        QVERIFY(team.waitFor(0, 2, true));
        QVERIFY(team.waitFor(2, 1, true));
        const auto conflict = reviewAssignments(team).first();
        team.posted(0, 1);
        const auto before = team.draft(0).preview();
        QVERIFY(!team.agree(conflict, ScopeChoice::LeftFirst));
        QVERIFY(team.agree(conflict, ScopeChoice::RightFirst));
        QCOMPARE(team.draft(0).preview(), before);
        QVERIFY(team.scopePending(0));
        QVERIFY(!team.scopePending(1));
        QVERIFY(!team.deliverScope(0, 99, 2));
        QVERIFY(team.deliverScope(0, 1, 2));
        QVERIFY(!team.scopePending(0));
        QVERIFY(team.agree(conflict, ScopeChoice::RightEdits));
        QVERIFY(team.scopePending(0));
        QVERIFY(team.waitFor(0, 2, false));
        QVERIFY(!team.prerequisites(0).contains(1));
        QVERIFY(team.assign(1, 1, false));
        QVERIFY(!team.agree(conflict, ScopeChoice::LeftFirst));
    }
};

QTEST_GUILESS_MAIN(TestAssignmentReview)
#include "test_assignment_review.moc"
