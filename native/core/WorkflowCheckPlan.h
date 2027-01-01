#pragma once

#include "core/ProjectLayout.h"
#include "core/RunConfig.h"
#include "core/WorkflowDefinition.h"

#include <QMap>

namespace je {

struct WorkflowCheckContext {
    ProjectLayout layout;
    QList<RunConfig> configs;
    QString interpreter;
    bool remote = false;
    bool unsaved = false;
    bool operator==(const WorkflowCheckContext&) const = default;
};

using WorkflowCheckBinding = std::variant<QString, BeforeLaunchTask>;

struct WorkflowCheckPlan {
    QList<RunCommand> commands;
    QByteArray configuration;
    QByteArray sources;
    QString preview;
    QString error;
    bool tests = false;
    bool pytest = false;

    bool valid() const { return error.isEmpty() && !commands.isEmpty(); }
    bool matches(const WorkflowCheckPlan& other) const;
};

QString workflowBindingProblem(const WorkflowCheckContext& project, const WorkflowCheckBinding& binding, const WorkflowCheck& check);
QString workflowConfigLabel(const QString& name);

// 只在背景解析本機設定。匯入的節點只能查詢本機報告。 / Worker only. Imported node IDs are lookup keys for a local report.
WorkflowCheckPlan prepareWorkflowCheck(const WorkflowCheckContext& project, const WorkflowCheckBinding& binding,
                                       const WorkflowCheck& check, const std::atomic_bool& cancel,
                                       RunPreparationMode mode = RunPreparationMode::Preview,
                                       const QStringList& localNodes = {});
SequencePlan matchWorkflowOrder(const SequencePlan& requested, const QMap<QString, QString>& local);

}  // namespace je
