#pragma once

#include "core/HandoffTeam.h"

class QWidget;

namespace je {

struct Coordination;

struct RerunSelection {
    QList<int> receipts;
    QHash<int, QStringList> reasons;
};

enum class ImpactPage { Paths, Changes };
QString destinationRange(const QString& path, int start, int count);
QString impactText(const HandoffTeam& team, const ChangeRef& ref);
bool reviewImpact(QWidget* parent, HandoffTeam& team, int row, const IntegrationReport* report,
                  const Coordination* comparison, const QStringList& details, RerunSelection& selection,
                  bool reportCurrent = false, ImpactPage page = ImpactPage::Paths);
void shareChangedItems(QWidget* parent, const HandoffTeam& team, const QMap<int, QStringList>& details);

}  // namespace je
