#pragma once

#include "core/WorkflowDefinition.h"
#include "core/SequencePackage.h"

namespace je {

struct WorkflowAssignments {
    QMap<QString, QSet<int>> rows;
    QMap<QString, int> primary;
    QMap<QString, QStringList> scope;
    QMap<QString, PartRole> roles;

    QString owner(const HandoffTeam& team, int part) const;
    QStringList issues(const HandoffTeam& team, const QString& step) const;
};

struct WorkflowStage {
    HandoffTeam team;
    WorkflowAssignments assignments;
    QString error;
};

struct WorkflowPacket {
    HandoffPackage package;
    std::optional<SequencePackage> sequence;
    QString error;
};

std::optional<WorkflowDefinition> expandWorkflow(WorkflowDefinition plan, const QMap<QString, QString>& inputs);
WorkflowStage prepareWorkflowStage(const WorkflowDefinition& plan, const QStringList& ids, HandoffTeam current,
                                   const HandoffDraft& context = {}, const QString& recipient = {});
QStringList workflowSequenceSteps(const WorkflowDefinition& plan, const QString& owner);
WorkflowPacket workflowPacket(const WorkflowStep& step, const QString& tree, const SequencePlan* order = nullptr);
HandoffDraft workflowPacketDraft(const HandoffPackage& package);

}  // namespace je
