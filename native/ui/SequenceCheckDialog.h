#pragma once

#include "core/SequenceRule.h"

class QDialog;

namespace je {

class SequenceRuns;

bool reviewOrders(QDialog* parent, SequenceRuns* runs, QList<SequenceRule>& rules, const QString& tree, int suggestion,
                  int& trial, int previous = 0);

}  // namespace je
