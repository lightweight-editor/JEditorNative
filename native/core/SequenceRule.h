#pragma once

#include "core/SequenceTrial.h"

namespace je {

inline constexpr int kSequenceHistoryLimit = 20;

class SequenceCounterexamples {
public:
    int latest(const QString& tree) const;
    void record(const QString& tree, int session);

private:
    QList<QPair<QString, int>> versions_;
};

struct SequenceRule {
    int before = 0;
    int after = 0;
    int control = 0;
    bool required = true;
    QString reviewed = {};
    int previous = 0;
    bool operator==(const SequenceRule&) const = default;
};

struct SequenceProof {
    const SequenceTrial* before = nullptr;
    const SequenceTrial* after = nullptr;
    const SequenceTrial* control = nullptr;
    bool sameConfiguration = false;
    bool sameMapping = false;
    int counterexample = 0;
    int fullRun = 0;
    const SequenceTrial* counterexampleTrial = nullptr;
};

struct SequenceReview {
    QStringList gaps;
    QStringList details;
    QString confirmation;
};

QString describeCounterexample(int session, const SequenceTrial* trial);
SequenceReview reviewSequence(const SequenceRule& rule, const SequenceProof& proof, const QString& tree);

}  // namespace je
