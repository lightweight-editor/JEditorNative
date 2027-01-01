#pragma once

#include "core/WorkflowAssignments.h"
#include "core/WorkflowRun.h"

namespace je {

struct WorkflowExchange {
    SourceRef source;
    HandoffPackage package;
    QList<ReplySheet> replies = {};
    QMap<QString, QString> decisions = {};
    QMap<QString, QString> files = {};
    QString packagePath;

    QString add(const SourceRef& expected, const QString& original, const QString& response, const QString& project);
    QString verify(const QString& project) const;
    QStringList disputed() const;
    QStringList gaps() const;
    void forget();
};

struct WorkflowSent {
    SourceRef source;
    QString error;
};

const WorkflowAttempt* workflowExport(const WorkflowRun& run, const QString& step);
WorkflowSent writeWorkflowPacket(const WorkflowPacket& packet, const QString& path, const QString& attachment = {});

}  // namespace je
