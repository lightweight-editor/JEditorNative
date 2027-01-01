#include "core/WorkflowRun.h"

#include "core/Settings.h"

#include <QCoreApplication>
#include <QUuid>

#include <algorithm>
#include <functional>

namespace je {

namespace {

using Action = WorkflowAction;
using Outcome = WorkflowOutcome;
using State = WorkflowState;
using Status = WorkflowStatus;

QString tr(const char* text) {
    return QCoreApplication::translate("WorkflowRun", text);
}

bool external(Action action) {
    return action == Action::Deliver || action == Action::Export || action == Action::Baseline || action == Action::Check;
}

bool allowedResult(Action action, Outcome outcome) {
    if (!external(action)) return outcome == Outcome::Recorded;
    if (outcome == Outcome::Pending || outcome == Outcome::Declined || outcome == Outcome::Unverified) return true;
    if (action == Action::Deliver) return outcome == Outcome::Pasted;
    if (action == Action::Export) return outcome == Outcome::Shared;
    return outcome == Outcome::Passed || outcome == Outcome::Failed || outcome == Outcome::Stopped;
}

bool applicable(const WorkflowStep& step, Action action, const WorkflowAttempt* previous) {
    if (const auto* check = step.check()) {
        return action == Action::Check || (action == Action::Baseline && check->mode == WorkflowCheck::Mode::Ordered);
    }
    if (!step.handoff()) return action == Action::Confirm;
    if (action == Action::Check || action == Action::Baseline) return false;
    if (action == Action::Confirm) {
        return previous && (previous->action == Action::TakeOver || previous->action == Action::Confirm
                            || previous->result.outcome == Outcome::Pasted);
    }
    return action != Action::Return || previous;
}

bool effective(const WorkflowAttempt& attempt) {
    if (attempt.result.outcome == Outcome::Declined) return false;
    return attempt.action != Action::Baseline || attempt.result.outcome == Outcome::Pending;
}

State stateFor(const WorkflowAttempt& attempt, const WorkflowSample& sample) {
    switch (attempt.result.outcome) {
    case Outcome::Pending: return State::Pending;
    case Outcome::Pasted:
    case Outcome::Shared:
    case Outcome::Unverified: return State::Review;
    case Outcome::Recorded:
        if (attempt.action == Action::Return) return State::Retry;
        if (attempt.action == Action::TakeOver) return State::Review;
        break;
    case Outcome::Failed:
    case Outcome::Stopped:
    case Outcome::Declined: return State::Retry;
    case Outcome::Passed: break;
    }
    return !sample.tree.isEmpty() && attempt.tree == sample.tree && sample.verified.contains(attempt.id)
               ? State::Complete : State::Stale;
}

void deriveRow(const WorkflowStep& step, const WorkflowRun& run, const WorkflowSample& sample, WorkflowBoard& board) {
    auto& row = board.rows[step.id];
    bool superseded = false;
    for (const auto& id : step.needs) {
        const auto prior = board.rows.value(id);
        if (prior.state != State::Complete) row.waitingFor.append(id);
        if (prior.latest > row.latest) superseded = true;
    }
    row.state = row.latest < 0 ? State::Ready : stateFor(run.attempts.at(row.latest), sample);
    if (row.state != State::Pending && !row.waitingFor.isEmpty()) row.state = State::Waiting;
    if (row.state == State::Complete && superseded) row.state = State::Stale;
    if (row.state != State::Complete) board.canAccept = false;
}

}  // namespace

QString workflowId() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

bool validAttempt(const WorkflowAttempt& attempt) {
    const auto& result = attempt.result;
    const bool sharing = result.outcome == Outcome::Shared;
    const bool pasted = result.outcome == Outcome::Pasted;
    if (QUuid(attempt.id).isNull() || !handoffFormat::validId(attempt.step) || !attempt.when.isValid() ||
        attempt.tree.isEmpty() || !handoffFormat::validTree(attempt.tree) ||
        !allowedResult(attempt.action, result.outcome) || (pasted ? result.receipt <= 0 : result.receipt != 0)) return false;
    if (sharing) return handoffFormat::validId(result.source.id) && result.source.digest.size() == 32;
    return result.source.id.isEmpty() && result.source.digest.isEmpty();
}

WorkflowRun WorkflowRun::start(const QString& project, const WorkflowDefinition& plan, const QByteArray& digest) {
    WorkflowRun run;
    run.id = workflowId();
    run.project = projectGroup(project);
    run.workflow = plan.id;
    run.digest = digest;
    run.created = QDateTime::currentDateTimeUtc();
    return run;
}

WorkflowBoard WorkflowRun::inspect(const WorkflowDefinition& plan, const WorkflowSample& sample) const {
    WorkflowBoard board;
    board.canAccept = status == Status::Active && !sample.tree.isEmpty() && !plan.steps.isEmpty() && plan.id == workflow;
    QMap<QString, const WorkflowStep*> remaining;
    for (const auto& step : plan.steps) remaining.insert(step.id, &step);
    for (int i = 0; i < attempts.size(); ++i) {
        const auto& attempt = attempts.at(i);
        if (effective(attempt)) board.rows[attempt.step].latest = i;
    }
    std::function<void(const QString&)> visit = [&](const QString& id) {
        const auto* step = remaining.take(id);
        if (!step) return;
        for (const auto& prior : step->needs) visit(prior);
        deriveRow(*step, *this, sample, board);
    };
    for (const auto& step : plan.steps) visit(step.id);
    return board;
}

const WorkflowAttempt* WorkflowRun::last(const QString& step) const {
    for (auto it = attempts.crbegin(); it != attempts.crend(); ++it) {
        if (it->step == step && effective(*it)) return &*it;
    }
    return nullptr;
}

bool WorkflowRun::pending() const {
    return std::any_of(attempts.cbegin(), attempts.cend(), [](const auto& item) {
        return item.result.outcome == Outcome::Pending;
    });
}

QString WorkflowRun::prepare(const WorkflowDefinition& plan, const QString& step, Action action, const WorkflowSample& sample) {
    if (status != Status::Active || attempts.size() >= kMaxAttempts || plan.id != workflow) return {};
    const auto* task = plan.find(step);
    if (!task || !applicable(*task, action, last(step))) return {};
    const auto row = inspect(plan, sample).rows.value(step);
    if (row.state == State::Pending || (!row.ready() && action != Action::Baseline)) return {};
    WorkflowAttempt attempt{workflowId(), step, action, sample.tree, QDateTime::currentDateTimeUtc(), {}};
    if (!external(action)) attempt.result.outcome = Outcome::Recorded;
    if (!validAttempt(attempt)) return {};
    attempts.append(attempt);
    return attempt.id;
}

WorkflowRecording WorkflowRun::record(const QString& key, const WorkflowResult& result) {
    using Record = WorkflowRecording;
    if (key.isEmpty() || result.outcome == Outcome::Pending || status == Status::Accepted || status == Status::Cancelled)
        return Record::Rejected;
    for (auto it = attempts.rbegin(); it != attempts.rend(); ++it) {
        if (it->id != key) continue;
        if (!external(it->action)) return Record::Rejected;
        if (it->result == result) return Record::Duplicate;
        auto completed = *it;
        completed.result = result;
        if (!validAttempt(completed)) return Record::Rejected;
        if (it->result.outcome != Outcome::Pending) {
            if (it->result.outcome == Outcome::Unverified ||
                std::any_of(attempts.rbegin(), it, [&](const auto& newer) { return newer.step == it->step; }))
                return Record::Rejected;
            it->result = {Outcome::Unverified};
            return Record::Conflict;
        }
        it->result = result;
        return Record::Stored;
    }
    return Record::Rejected;
}

bool WorkflowRun::accept(const WorkflowDefinition& plan, const WorkflowSample& sample) {
    if (pending() || !inspect(plan, sample).canAccept) return false;
    status = Status::Accepted;
    acceptedTree = sample.tree;
    return true;
}

bool WorkflowRun::setStatus(Status to) {
    if (status == Status::Cancelled || status == Status::Accepted || to == Status::Accepted) return false;
    if (pending() && to == Status::Cancelled) return false;
    status = to;
    return true;
}

QString workflowActionName(WorkflowAction value) {
    switch (value) {
    case WorkflowAction::Deliver: return tr("Paste handoff");
    case WorkflowAction::Export: return tr("Share handoff file");
    case WorkflowAction::Baseline: return tr("Before the fix");
    case WorkflowAction::Check: return tr("Run a check");
    case WorkflowAction::TakeOver: return tr("Take over locally");
    case WorkflowAction::Confirm: return tr("Confirm step");
    case WorkflowAction::Return: return tr("Request changes");
    }
    return {};
}

QString workflowResultName(WorkflowOutcome value) {
    switch (value) {
    case WorkflowOutcome::Pending: return tr("Check the outcome before retrying");
    case WorkflowOutcome::Declined: return tr("Not delivered");
    case WorkflowOutcome::Pasted: return tr("Pasted, press Enter to send");
    case WorkflowOutcome::Shared: return tr("File exported");
    case WorkflowOutcome::Passed: return tr("Passed");
    case WorkflowOutcome::Failed: return tr("Failed");
    case WorkflowOutcome::Stopped: return tr("Stopped");
    case WorkflowOutcome::Recorded: return tr("Recorded");
    case WorkflowOutcome::Unverified: return tr("Outcome not verified");
    }
    return {};
}

QString workflowStateName(WorkflowState value) {
    switch (value) {
    case WorkflowState::Waiting: return tr("Waiting for earlier steps");
    case WorkflowState::Ready: return tr("Ready");
    case WorkflowState::Pending: return tr("Check the outcome");
    case WorkflowState::Review: return tr("Needs review");
    case WorkflowState::Retry: return tr("Try again");
    case WorkflowState::Stale: return tr("Recheck evidence");
    case WorkflowState::Complete: return tr("Verified");
    }
    return {};
}

QString workflowStatusName(WorkflowStatus value) {
    switch (value) {
    case WorkflowStatus::Active: return tr("Active");
    case WorkflowStatus::Paused: return tr("Paused");
    case WorkflowStatus::Cancelled: return tr("Cancelled");
    case WorkflowStatus::Accepted: return tr("Accepted");
    }
    return {};
}

}  // namespace je
