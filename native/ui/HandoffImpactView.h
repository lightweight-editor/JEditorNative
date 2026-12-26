#pragma once

#include "core/HandoffTeam.h"

class QWidget;

namespace je {

struct Coordination;

struct RerunSelection {
    QList<int> receipts;
    QHash<int, QStringList> reasons;
};

bool reviewImpact(QWidget* parent, HandoffTeam& team, int row, const IntegrationReport* report,
                  const Coordination* comparison, const QStringList& details, RerunSelection& selection);
void shareChangedItems(QWidget* parent, const HandoffTeam& team, const QMap<int, QStringList>& details);

}  // namespace je
