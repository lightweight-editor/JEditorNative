#pragma once

#include "core/HandoffTeam.h"

namespace je {

struct ChangeImpact {
    QList<int> rows;
    QList<int> owners;
    QList<int> downstream;
    QList<int> trials;
};

ChangeImpact traceChange(const HandoffTeam& team, const ChangeRef& ref);

struct RemainingWork {
    QString tree;
    QMap<int, QStringList> reasons;
    QMap<int, SequenceTrial> trials;
    QSet<int> observations;
};

HandoffDraft gapDraft(const HandoffTeam& team, int owner, const IntegrationReport* report, const RemainingWork& work);

}  // namespace je
