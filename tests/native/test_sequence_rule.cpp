#include "core/SequenceRule.h"

#include <QTest>

using namespace je;

namespace {

SequenceTrial sample(int session, const QString& tree, bool pass) {
    SequenceTrial trial;
    trial.session = session;
    trial.tree = tree;
    trial.plan = {{"test_cap.py::test_currency", "test_cap.py::test_refund"}, 1};
    trial.processComplete = true;
    auto& sequence = trial.sequence;
    sequence.issue = SequenceIssue::None;
    sequence.requested = trial.plan.nodes;
    for (int i = 0; i < 2; ++i) {
        CaseStep step;
        step.node = sequence.requested.at(i);
        step.started = step.finished = step.collected = step.reportIndex = i;
        step.setup = step.teardown = CaseOutcome::Passed;
        step.call = !pass && i ? CaseOutcome::Failed : CaseOutcome::Passed;
        sequence.steps.append(step);
        StepEvidence evidence;
        evidence.conditions = {"test", "cfg", "fixture", {}, {}, "3.12.4"};
        if (!step.passed()) {
            evidence.failureFile = "test_cap.py";
            evidence.failureLine = 6;
        }
        trial.evidence.append(evidence);
    }
    return trial;
}

}  // namespace

class TestSequenceRule : public QObject {
    Q_OBJECT

private slots:
    void boundsCounterexamplesByTheMostRecentlyFailedVersions() {
        SequenceCounterexamples failures;
        failures.record({}, 1);
        failures.record("ignored", 0);
        QCOMPARE(failures.latest({}), 0);
        QCOMPARE(failures.latest("ignored"), 0);
        for (int id = 1; id <= kSequenceHistoryLimit; ++id) failures.record(QString::number(id), id);
        const auto saved = failures;
        const int next = kSequenceHistoryLimit + 1;
        failures.record("1", next);
        failures.record("1", 1);
        failures.record("new", next + 1);
        QCOMPARE(failures.latest("1"), next);
        QCOMPARE(failures.latest("2"), 0);
        QCOMPARE(failures.latest("new"), next + 1);
        QCOMPARE(saved.latest("1"), 1);
        QCOMPARE(saved.latest("2"), 2);
    }

    void requiresOriginalOrderCurrentTreeAndFullRun() {
        auto before = sample(1, "v1", false);
        auto after = sample(2, "v2", true);
        const SequenceRule rule{1, 2};
        SequenceProof proof{&before, &after, nullptr, true, true};
        const auto blocked = [&] { return !reviewSequence(rule, proof, "v2").gaps.isEmpty(); };
        QVERIFY(blocked());
        proof.fullRun = 3;
        QVERIFY(!blocked());
        QVERIFY(!reviewSequence(rule, proof, "v3").gaps.isEmpty());
        proof.sameConfiguration = false;
        QVERIFY(blocked());
        proof.sameConfiguration = true;
        after.plan = after.plan.targetFirst();
        after.sequence.steps.swapItemsAt(0, 1);
        after.sequence.requested = after.plan.nodes;
        QVERIFY(blocked());
        after = sample(2, "v2", true);
        after.sequence.steps[0].call = CaseOutcome::Skipped;
        QVERIFY(blocked());
        after = sample(2, "v2", true);
        after.cancelled = true;
        QVERIFY(blocked());
        proof.after = nullptr;
        QVERIFY(blocked());
        QVERIFY(reviewSequence({1, 2, 0, false}, proof, "v2").gaps.isEmpty());
    }

    void changesRequireANewReview() {
        const auto before = sample(1, "v1", false);
        auto after = sample(3, "v2", true);
        SequenceRule rule{1, 3};
        SequenceProof proof{&before, &after, nullptr, true, true, 0, 4};
        after.evidence[1].conditions.testDigest = "new assertion";
        const auto review = [&] { return reviewSequence(rule, proof, "v2"); };
        QVERIFY(!review().gaps.isEmpty());
        rule.reviewed = review().confirmation;
        QVERIFY(!rule.reviewed.isEmpty());
        QVERIFY(review().gaps.isEmpty());
        proof.counterexample = 2;
        const auto failure = sample(2, "v2", false);
        proof.counterexampleTrial = &failure;
        QVERIFY(review().details.join('\n').contains("Target failed"));
        QVERIFY(!review().gaps.isEmpty());
        rule.reviewed = review().confirmation;
        QVERIFY(review().gaps.isEmpty());
        proof.counterexample = 5;
        QVERIFY(review().details.join('\n').contains("Source expired"));
        QVERIFY(!review().gaps.isEmpty());
        QVERIFY(review().confirmation.isEmpty());
        proof.counterexample = 0;
        after.evidence[1].conditions.testDigest.clear();
        QVERIFY(!review().gaps.isEmpty());
        QVERIFY(review().confirmation.isEmpty());
    }

    void stopsOnMissingFailedOrChangedSources() {
        auto before = sample(1, "v1", true);
        auto after = sample(4, "v2", true);
        SequenceProof proof{&before, &after, nullptr, true, true, 0, 3};
        const auto review = [&] { return reviewSequence({1, 4}, proof, "v2"); };
        QVERIFY(!review().gaps.isEmpty());
        before = sample(1, "v1", false);
        QVERIFY(review().gaps.isEmpty());
        proof.sameMapping = false;
        QVERIFY(!review().gaps.isEmpty());
        proof.sameMapping = true;
        after.evidence[0].conditions.configDigest = "other";
        QVERIFY(!review().gaps.isEmpty());
        after = sample(4, "v2", true);
        after.sequence.steps[1].node = "renamed.py::test_other";
        QVERIFY(!review().gaps.isEmpty());
        proof.before = nullptr;
        QVERIFY(!review().gaps.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestSequenceRule)
#include "test_sequence_rule.moc"
