#pragma once

class QWidget;

namespace je {

struct HandoffTeam;
class HandoffHistory;

bool editAssignmentScopes(QWidget* parent, HandoffTeam& team, const HandoffHistory& history, int initial);

}  // namespace je
