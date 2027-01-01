#pragma once

#include "core/WorkflowImport.h"

#include <QDateTime>
#include <QMap>

namespace je {

struct WorkflowTemplate {
    QString id;
    QString name = {};
    QByteArray digest = {};
    QByteArray base = {};
    QByteArray revision = {};
    QDateTime modified = {};
    bool archived = false;
    QString error = {};
};

struct WorkflowLibrary {
    QString config;

    QList<WorkflowTemplate> list() const;
    WorkflowTemplate current(const QString& id) const;
    QList<WorkflowTemplate> versions(const QString& id) const;
    WorkflowRead load(const QString& id, const QByteArray& digest) const;
    WorkflowImportNotes notes(const QString& id, const QByteArray& digest) const;

    QString save(const WorkflowDefinition& plan, const QByteArray& expected,
                 const std::optional<WorkflowDefinition>& imported = {}, const WorkflowImportNotes& notes = {}) const;
    QString archive(const WorkflowTemplate& entry, bool archived) const;
    QString repair(const WorkflowDefinition& plan, const QByteArray& digest) const;
};

QStringList teamWorkflowFiles(const QString& folder);
WorkflowRead readWorkflowFile(const QString& path, const QString& project = {});
QString exportWorkflow(const QString& path, const WorkflowDefinition& plan);

enum class WorkflowChoiceSide { Local, Incoming };

struct WorkflowDifference {
    QString path;
    QString base;
    QString local;
    QString incoming;
    bool conflict = false;
    WorkflowChoiceSide side = WorkflowChoiceSide::Local;
};

struct WorkflowMerge {
    std::optional<WorkflowDefinition> plan;
    QList<WorkflowDifference> differences;
    QString error;
    int unresolved = 0;
};

WorkflowMerge mergeWorkflow(const std::optional<WorkflowDefinition>& base,
                            const WorkflowDefinition& local, const WorkflowDefinition& incoming,
                            const QMap<QString, WorkflowChoiceSide>& choices = {});

}  // namespace je
