#pragma once

#include "core/WorkflowImport.h"

namespace je {

enum class WorkflowInsert { Blank, Copy, Split };

bool renameWorkflowStep(WorkflowDefinition& plan, int index, const QString& id);
bool renameWorkflowInput(WorkflowDefinition& plan, int index, const QString& id);
QStringList affectedWorkflowSteps(const WorkflowDefinition& plan, int index);
int insertWorkflowStep(WorkflowDefinition& plan, int index, WorkflowInsert how);
bool removeWorkflowStep(WorkflowDefinition& plan, int index, bool detach);

struct WorkflowPreview {
    QByteArray json;
    QString error;
    QStringList missing;
    QList<QStringList> stages;
    bool sourceChanged = false;
};

// 只在背景核對選取檔案，不載入組態或執行程式。
// Check the chosen files on a worker. Preview neither loads configurations nor starts processes.
WorkflowPreview previewWorkflow(const WorkflowDefinition& plan, const QString& project, const QList<WorkflowSource>& sources = {});

}  // namespace je
