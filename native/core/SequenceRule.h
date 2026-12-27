#pragma once

#include "core/SequenceTrial.h"

namespace je {

struct SequenceRule {
    int before = 0;
    int after = 0;
    int control = 0;
    bool required = true;
    QString reviewed;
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
};

struct SequenceReview {
    QStringList gaps;
    QStringList details;
    QString confirmation;
};

SequenceReview reviewSequence(const SequenceRule& rule, const SequenceProof& proof, const QString& tree);

}  // namespace je
