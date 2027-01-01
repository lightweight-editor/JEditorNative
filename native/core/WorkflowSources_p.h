#pragma once

#include "core/WorkflowImport.h"

namespace je::workflow {

void structuredRows(WorkflowSource& input, const QByteArray& bytes, const QString& project);
QString ruleKey(const QString& text);

}  // namespace je::workflow
