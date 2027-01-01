#pragma once

#include "core/WorkflowDefinition.h"
#include "core/HandoffReply.h"

#include <QDateTime>
#include <QSet>

namespace je {

enum class WorkflowAction { Deliver, Export, Baseline, Check, TakeOver, Confirm, Return };
enum class WorkflowOutcome { Pending, Declined, Pasted, Shared, Passed, Failed, Stopped, Recorded, Unverified };
enum class WorkflowRecording { Rejected, Stored, Duplicate, Conflict };
enum class WorkflowStatus { Active, Paused, Cancelled, Accepted };
enum class WorkflowState { Waiting, Ready, Pending, Review, Retry, Stale, Complete };

struct WorkflowResult {
    WorkflowOutcome outcome = WorkflowOutcome::Pending;
    int receipt = 0;
    SourceRef source = {};
    bool operator==(const WorkflowResult&) const = default;
};

struct WorkflowAttempt {
    QString id;
    QString step;
    WorkflowAction action;
    QString tree;
    QDateTime when;
    WorkflowResult result;
};

struct WorkflowSample {
    QString tree;
    QSet<QString> verified = {};
};

struct WorkflowRow {
    WorkflowState state = WorkflowState::Waiting;
    QStringList waitingFor;
    int latest = -1;
    bool ready() const { return waitingFor.isEmpty() && state != WorkflowState::Pending; }
};

struct WorkflowBoard {
    QMap<QString, WorkflowRow> rows;
    bool canAccept = false;
};

struct WorkflowRun {
    static constexpr int kMaxAttempts = 4096;
    QString id;
    QString project;
    QString workflow;
    QByteArray digest;
    QDateTime created;
    WorkflowStatus status = WorkflowStatus::Active;
    QString acceptedTree;
    QList<WorkflowAttempt> attempts;
    QString initialTree;

    static WorkflowRun start(const QString& project, const WorkflowDefinition& plan, const QByteArray& digest);
    WorkflowBoard inspect(const WorkflowDefinition& plan, const WorkflowSample& sample) const;
    QString prepare(const WorkflowDefinition& plan, const QString& step, WorkflowAction action, const WorkflowSample& sample);
    WorkflowRecording record(const QString& key, const WorkflowResult& result);
    bool accept(const WorkflowDefinition& plan, const WorkflowSample& sample);
    bool setStatus(WorkflowStatus to);
    bool pending() const;
    const WorkflowAttempt* last(const QString& step) const;
};

QString workflowId();
bool validAttempt(const WorkflowAttempt& attempt);
QString workflowActionName(WorkflowAction action);
QString workflowResultName(WorkflowOutcome outcome);
QString workflowStateName(WorkflowState state);
QString workflowStatusName(WorkflowStatus status);

}  // namespace je
