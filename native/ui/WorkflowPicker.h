#pragma once

#include "core/WorkflowImport.h"

class QWidget;

namespace je::workflowUi {

struct PickedWorkflow {
    WorkflowDraft draft;
    QList<WorkflowSource> sources;
};

std::optional<PickedWorkflow> pickSources(QWidget* parent, const QString& project, const WorkflowDefinition& initial,
                                          const QList<WorkflowSource>& previous);

}  // namespace je::workflowUi
