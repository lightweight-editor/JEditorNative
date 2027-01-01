#include "ui/AgentWorkflows.h"

#include "ui/WorkflowShareDialog.h"

namespace je {

void AgentWorkflows::launch(const QString& id, bool baseline, quint64 token) {
    if (!editable() || busy() || run().pending()) return checks_->authorize(token, {}, {});
    revoke();
    refresh([this, id, baseline, token](bool ok) {
        if (!ok || !editable() || id != selected()) return checks_->authorize(token, {}, {});
        const auto action = baseline ? Action::Baseline : Action::Check;
        session_->prepare(plan_, id, action, sample_, [this, token, tree = sample_.tree](const QString& attempt) {
            if (closing_) return;
            checks_->authorize(token, attempt, tree);
        });
    });
}

void AgentWorkflows::settled(const QString& id, const QString& attempt, bool baseline, bool passed, const QString& reason,
                             int session, WorkflowCheckStatus status) {
    if (closing_ || run().id.isEmpty()) return;
    const auto* current = run().last(id);
    if (!current || current->id != attempt || (current->action == Action::Baseline) != baseline) return;
    const auto result = status == WorkflowCheckStatus::NotStarted ? Outcome::Declined
                        : status == WorkflowCheckStatus::Unverified ? Outcome::Unverified
                        : status == WorkflowCheckStatus::Cancelled ? Outcome::Stopped
                        : status == WorkflowCheckStatus::Passed && passed ? Outcome::Passed : Outcome::Failed;
    auto text = reason.isEmpty() ? workflowResultName(result) : reason;
    if (session) text = tr("Report %1 · %2").arg(session).arg(text);
    reasons_[id] = text;
    notice(text);
    dirty_ = true;
    checkFinished_ = true;
    session_->settle(run().id, attempt, {result});
}

void AgentWorkflows::reserve(const QString& step, const QString& tree, WorkflowLink::Resume resume) {
    if (!editable() || busy() || checks_->busy() || run().pending() || !link_->linked(step)) return resume({});
    revoke();
    refresh([this, step, tree, resume](bool ok) {
        if (!ok || !editable() || !link_->linked(step) || (!tree.isEmpty() && tree != sample_.tree)) return resume({});
        const auto problem = coordinationProblem(step);
        if (!problem.isEmpty()) {
            notice(problem);
            return resume({});
        }
        const auto runId = run().id;
        const auto version = sample_.tree;
        session_->prepare(plan_, step, Action::Deliver, sample_, [this, runId, version, step, resume](const QString& attempt) {
            if (attempt.isEmpty()) return resume({});
            auto permit = std::make_shared<WorkflowDelivery>();
            permit->tree = version;
            permit->current = [self = QPointer(this), runId, attempt, step, version] {
                return self && !self->closing_ && self->session_->authorized(runId, attempt) &&
                       self->link_->linked(step) && self->sample_.tree == version && !self->dirty_;
            };
            permit->finished = [self = QPointer(this), runId, attempt, step](int number) {
                if (!self || self->closing_) return;
                if (number && self->session_->authorized(runId, attempt)) {
                    self->inbox_.remove(step);
                    self->replyErrors_.remove(step);
                    self->confirmations_.remove(step);
                }
                self->session_->settle(runId, attempt, {number ? Outcome::Pasted : Outcome::Declined, number});
                self->notice(number ? tr("Pasted as #%1. Check the terminal and press Enter to send.").arg(number)
                                    : tr("Nothing was pasted. Your previous evidence is unchanged."));
            };
            resume(std::move(permit));
        });
    });
}

void AgentWorkflows::revoke() {
    if (share_) share_->reject();
    share_.clear();
}

void AgentWorkflows::shareStep() {
    if (!editable() || busy() || run().pending()) return;
    const auto* step = original_.find(selected());
    if (!step || board_.rows.value(step->id).state == State::Complete) return;
    revoke();
    const auto* prior = run().last(step->id);
    const auto attempt = prior ? prior->id : workflowId();
    auto* dialog = new WorkflowShareDialog(project_, run().id, QString::fromLatin1(run().digest.toHex()),
                                           attempt, *step, this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    share_ = dialog;
    dialog->show();
}

}  // namespace je
