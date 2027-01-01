#include "ui/WorkflowLink.h"

#include "ui/AgentHandoffDialog.h"

#include <QComboBox>
#include <QMessageBox>

namespace je {

WorkflowLink::WorkflowLink(AgentHandoffDialog* dialog, QObject* parent) : QObject(parent), dialog_(dialog) {
    dialog->workflow_ = this;
}

HandoffDraft WorkflowLink::context() const {
    if (!dialog_ || dialog_->activePart_ >= 0 || dialog_->replyGuard_ || dialog_->gapsUnchanged_) return {};
    return dialog_->draft_;
}

QString WorkflowLink::stage(const WorkflowDefinition& plan, const QStringList& ids, const QString& includeContextFor) {
    if (!dialog_ || !dialog_->form_->isEnabled() || dialog_->activePart_ >= 0 || hasStage())
        return tr("Finish the current stage before starting another.");
    auto selected = context();
    if (!dialog_->draft_.empty() && (includeContextFor.isEmpty() || selected.empty()))
        return tr("Keep or clear the existing handoff before preparing a new one.");
    if (!selected.empty()) {
        const auto problem = dialog_->problem();
        if (!problem.isEmpty()) return problem;
    }
    QList<HandoffItem> stops;
    selected.items.removeIf([&](const HandoffItem& item) {
        if (item.kind != HandoffItem::Kind::DebugStop) return false;
        if (item.included) stops.append(item);
        return true;
    });
    auto stage = prepareWorkflowStage(plan, ids, dialog_->team_, selected, includeContextFor);
    if (!stage.error.isEmpty()) return stage.error;
    if (!stops.isEmpty()) {
        stopOwner_ = includeContextFor;
        stopItems_ = stops;
        currentStop_ = dialog_->currentStop_;
    }
    assignments_ = std::move(stage.assignments);
    dialog_->team_ = std::move(stage.team);
    if (!dialog_->draft_.empty()) dialog_->clearDraft();
    emit dialog_->receiptsChanged();
    return {};
}

void WorkflowLink::addStop(int part) {
    if (!stopOwner_.isEmpty() && assignments_.owner(dialog_->team_, part) == stopOwner_) {
        dialog_->draft_.items.append(stopItems_);
        dialog_->currentStop_ = currentStop_;
    }
}

QStringList WorkflowLink::issues(const QString& step) const {
    return assignments_.issues(dialog_->team_, step);
}

QString WorkflowLink::prepare(const QString& step, const QString& tree) {
    if (!dialog_ || !linked(step) || tree.isEmpty()) return tr("Refresh the saved version and prepare this stage.");
    if (!dialog_->draft_.empty()) {
        if (draftStep() != step) return tr("Another handoff draft is still open.");
        dialog_->edit();
        return {};
    }
    const auto gaps = issues(step);
    if (!gaps.isEmpty()) return gaps.join('\n');
    const auto& team = dialog_->team_;
    const int part = assignments_.primary.value(step, -1);
    if (part < 0 || part >= team.parts.size() || assignments_.owner(team, part) != step)
        return tr("Choose the current owner in the work plan.");
    if (team.parts[part].receipt || team.parts[part].role == PartRole::Self) {
        review(step, false);
        return {};
    }
    const auto blockers = team.blockers(part, dialog_->history_, tree);
    if (!blockers.isEmpty()) return blockers.join('\n');
    dialog_->teamTree_ = tree;
    dialog_->edit();
    dialog_->preparePart(part, tree);
    return {};
}

void WorkflowLink::openPlan(const QString& step) {
    if (dialog_) dialog_->openPlan(assignments_.primary.value(step));
}

void WorkflowLink::review(const QString& step, bool tests) {
    if (!dialog_) return;
    const auto& team = dialog_->team_;
    for (int i = 0; i < team.parts.size(); ++i) {
        if (assignments_.owner(team, i) == step && team.parts.at(i).receipt) {
            dialog_->openReceipt(team.parts.at(i).receipt, tests);
            return;
        }
    }
    openPlan(step);
}

void WorkflowLink::checkIntegration() {
    if (!dialog_) return;
    if (!dialog_->isVisible()) dialog_->edit();
    dialog_->checkTeam();
}

bool WorkflowLink::canRetire() const {
    return dialog_ && hasStage() && dialog_->form_->isEnabled() && dialog_->draft_.empty();
}

void WorkflowLink::retire() {
    if (!canRetire()) return;
    const auto local = dialog_->team_.localTestNumbers();
    end();
    dialog_->team_.finish();
    dialog_->releaseHandoffs(dialog_->history_.reconcile({}), local);
    dialog_->refreshTargets();
}

void WorkflowLink::end() {
    if (!hasStage()) return;
    emit endingStage();
    assignments_ = {};
    stopOwner_.clear();
    stopItems_.clear();
    currentStop_ = {};
    receipts_.clear();
}

QString WorkflowLink::draftStep() const {
    if (dialog_->activePart_ >= 0) return assignments_.owner(dialog_->proposedTeam(), dialog_->activePart_);
    return receipts_.value(dialog_->draft_.source);
}

void WorkflowLink::record(const QString& step, int number) {
    receipts_.insert(number, step);
    const auto* entry = dialog_->history_.find(number);
    if (entry && assignments_.roles.value(step) != PartRole::Review) {
        authors_.insert(entry->terminal);
        if (!entry->agentId.isEmpty()) authors_.insert(entry->agentId);
    }
    if (step == stopOwner_) {
        stopItems_.clear();
        currentStop_ = {};
        stopOwner_.clear();
    }
}

bool WorkflowLink::confirmReviewer(const QString& step, const QString& terminal, const QString& agent) const {
    if (assignments_.roles.value(step) != PartRole::Review) return true;
    if (authors_.contains(terminal) || (!agent.isEmpty() && authors_.contains(agent))) return false;
    QMessageBox box(QMessageBox::Question, tr("Independent review"),
                    tr("Confirm that %1 is independent of the original author. Reviewers must not edit files.").arg(terminal),
                    QMessageBox::Yes | QMessageBox::Cancel, dialog_);
    box.setTextFormat(Qt::PlainText);
    box.setDefaultButton(QMessageBox::Cancel);
    return box.exec() == QMessageBox::Yes;
}

void AgentHandoffDialog::offerDraft(std::optional<Checkpoint> point) {
    const auto step = workflow_ ? workflow_->draftStep() : QString();
    if (step.isEmpty() && (!workflow_ || !workflow_->hasStage() || activePart_ < 0))
        return offerValidated(point, {});
    const int generation = generation_;
    const auto target = requestedTarget_;
    const auto gaps = workflow_->assignments_.issues(proposedTeam(), step);
    if (step.isEmpty() || !target || !gaps.isEmpty() || !workflow_->reserve ||
        !workflow_->confirmReviewer(step, target->terminal, target->id)) {
        notice_ = gaps.isEmpty() ? tr("Check the workflow, scope and independent recipient.") : gaps.join('\n');
        setBusy(false);
        return;
    }
    if (generation != generation_ || !isVisible() || !workflow_) return;
    const auto text = draft_.preview();
    const auto version = activePart_ >= 0 || gapsUnchanged_ || replyGuard_ ? activeVersion_ : QString();
    auto resume = [this, guard = QPointer(this), generation, step, text, point](std::shared_ptr<WorkflowDelivery> permit) {
        if (!guard || !isVisible() || generation != generation_) return;
        if (!permit || !workflow_ || step != workflow_->draftStep() || text != draft_.preview()) {
            notice_ = tr("Nothing pasted. Check the workflow and saved version.");
            setBusy(false);
            return;
        }
        auto callback = std::move(permit->finished);
        permit->finished = [link = workflow_, step, callback](int number) {
            if (number && link) link->record(step, number);
            if (callback) callback(number);
        };
        offerValidated(point, std::move(permit));
    };
    workflow_->reserve(step, version, std::move(resume));
}

void AgentHandoffDialog::acceptHandover(const Handover& preview, const QString& tree) {
    if (!workflow_ || !workflow_->hasStage()) return applyHandover(preview, tree);
    const auto step = workflow_->assignments_.owner(team_, preview.request.part);
    if (step.isEmpty() || !workflow_->takeOver) return;
    setBusy(true);
    workflow_->takeOver(step, tree, [this, guard = QPointer(this), generation = generation_, preview, tree](bool ok) {
        if (!guard || generation_ != generation || !isVisible()) return;
        setBusy(false);
        if (ok) applyHandover(preview, tree);
    });
}

}  // namespace je
