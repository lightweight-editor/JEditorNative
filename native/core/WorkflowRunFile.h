#pragma once

#include "core/WorkflowRun.h"

#include <memory>
#include <optional>

class QLockFile;

namespace je {

struct WorkflowListing {
    QString run;
    QString workflow;
    QByteArray digest;
    QDateTime modified;
    WorkflowStatus status = WorkflowStatus::Active;
    int attempts = 0;
    int unresolved = 0;
    bool readable = false;
};

QByteArray encodeWorkflowRun(const WorkflowRun& run);
std::optional<WorkflowRun> decodeWorkflowRun(const QByteArray& data);

class WorkflowRunFile final {
public:
    WorkflowRunFile(QString config, const QString& project, const QString& runId);
    ~WorkflowRunFile();

    static QList<WorkflowListing> list(const QString& config, const QString& project);
    QString create(const WorkflowRun& run);
    QString open(WorkflowRun& run);
    QString save(const WorkflowRun& run);
    QString remove();
    bool writable() const;
    QString path() const { return path_; }

private:
    bool lock();
    bool matches() const;
    QString project_;
    QString id_;
    QString path_;
    std::unique_ptr<QLockFile> lock_;
    QByteArray bytes_;
};

}  // namespace je
