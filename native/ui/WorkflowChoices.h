#pragma once

#include "core/WorkflowLibrary.h"

class QWidget;
class QLabel;
class QPushButton;
class QPlainTextEdit;

namespace je {

QLabel* workflowLabel(const QString& text = {});
QPushButton* workflowButton(const QString& text, const char* name);
QPlainTextEdit* workflowText(const char* name);
bool workflowConfirm(QWidget* parent, const QString& title, const QString& prompt, const QString& details = {});
QString workflowVersion(const QByteArray& digest);
QString workflowOutline(const WorkflowDefinition& plan);
QString workflowRequirement(const WorkflowStep& step);
QString workflowRole(const WorkflowStep& step);

std::optional<WorkflowDefinition> compareWorkflow(QWidget* parent, const std::optional<WorkflowDefinition>& base,
                                                  const WorkflowDefinition& local, const WorkflowDefinition& incoming);
std::optional<WorkflowDefinition> chooseWorkflowItems(QWidget* parent, const WorkflowDefinition& plan, bool sharing);
std::optional<WorkflowDefinition> workflowInputs(QWidget* parent, const WorkflowDefinition& plan);

}  // namespace je
