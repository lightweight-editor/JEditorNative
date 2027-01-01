#pragma once

#include "core/WorkflowImport.h"

class QWidget;

namespace je {

std::optional<WorkflowDefinition> editWorkflow(QWidget* parent, const QString& project, const WorkflowDefinition& initial,
                                               bool importSources, WorkflowImportNotes* notes = nullptr,
                                               std::optional<WorkflowDefinition>* original = nullptr);

}  // namespace je
