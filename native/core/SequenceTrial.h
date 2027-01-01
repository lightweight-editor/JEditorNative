#pragma once

#include "core/PytestResults.h"

#include <QSet>

namespace je {

struct SequencePlan {
    static constexpr int kLimit = 50;
    QStringList nodes;
    int target = -1;
    QSet<int> required = {};

    bool valid() const;
    SequencePlan single() const;
    SequencePlan targetFirst() const;
    SequencePlan reduce(bool removeFirst) const;
    bool sameRequest(const SequencePlan& other) const;
    bool reductionOf(const SequencePlan& original) const;
};

struct StepEvidence {
    TestConditions conditions;
    int line = -1;
    QString failureFile;
    int failureLine = -1;
    double seconds = 0;
};

enum class TrialStatus { Unavailable, Cancelled, Incomplete, Reordered, Skipped, Changed, FailedBefore, FailedTarget, FailedOther, Passed };

struct SequenceTrial {
    int session = 0;
    QDateTime began;
    QString tree;
    CaseSequence sequence;
    SequencePlan plan;
    QList<StepEvidence> evidence;
    bool cancelled = false;
    bool processComplete = false;
    bool variant = false;
    QString origin;

    int targetStep() const;
    TrialStatus status() const;
    bool sameFailure(const SequenceTrial& other) const;
    bool comparable(const SequenceTrial& other) const;
};

QList<StepEvidence> sequenceEvidence(const CaseSequence& order, const QList<TestCaseResult>& results,
                                    const QHash<QString, TestConditions>& conditions);
QString trialStatusText(TrialStatus status);
QString stageName(CaseStage stage);

}  // namespace je
