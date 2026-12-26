#include "core/HandoffTeam.h"
#include "core/WorktreeComparison.h"

#include <QtTest>

class TestHandoffImpact final : public QObject {
    Q_OBJECT
private slots:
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
