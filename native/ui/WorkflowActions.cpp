#include "ui/AgentWorkflows.h"

#include "ui/AgentHandoffDialog.h"
#include "ui/WorkflowChoices.h"

#include <QCheckBox>
#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QVBoxLayout>

namespace je {

namespace {

using Dialog = AgentWorkflows;

struct StageChoice {
    QStringList steps;
    QString recipient;
};

StageChoice chooseStage(QWidget* parent, const WorkflowDefinition& plan, const QString& chosen, bool single,
                        const HandoffDraft& context) {
    QDialog dialog(parent);
    dialog.setObjectName("workflowChooseStage");
    dialog.setWindowTitle(Dialog::tr("Prepare assignments"));
    dialog.resize(620, 470);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(workflowLabel(Dialog::tr("Choose up to %1 assignments. Prepare the rest in a later stage. "
                                               "Nothing is pasted until you choose a recipient and confirm the draft.")
                                    .arg(HandoffTeam::kLimit)));
    auto* rows = new QListWidget;
    rows->setObjectName("workflowStageSteps");
    for (const auto& step : plan.steps) {
        if (!step.handoff() || (single && step.id != chosen)) continue;
        auto* item = new QListWidgetItem(step.id + QStringLiteral(" · ") + workflowRole(step) + QStringLiteral(" · ") + step.goal, rows);
        item->setData(Qt::UserRole, step.id);
        item->setCheckState(step.id == chosen ? Qt::Checked : Qt::Unchecked);
        if (step.id == chosen) rows->setCurrentItem(item);
    }
    layout->addWidget(rows);
    auto* recipient = new QComboBox;
    recipient->setObjectName("workflowDraftOwner");
    recipient->setVisible(!context.empty());
    layout->addWidget(recipient);
    auto* preview = workflowText("workflowStagePreview");
    layout->addWidget(preview);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    StageChoice result;
    const auto show = [&] {
        result.recipient = recipient->currentData().toString();
        QStringList text;
        for (const auto& id : std::as_const(result.steps)) {
            text << workflowRequirement(*plan.find(id));
            if (result.recipient == id) text << Dialog::tr("Selected handoff context") << context.preview();
        }
        preview->setPlainText(text.join(QStringLiteral("\n\n")));
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!result.steps.isEmpty() && result.steps.size() <= HandoffTeam::kLimit &&
                                                          (context.empty() || !result.recipient.isEmpty()));
    };
    const auto update = [&] {
        const auto prior = result.recipient;
        result.steps.clear();
        for (int i = 0; i < rows->count(); ++i)
            if (rows->item(i)->checkState() == Qt::Checked) result.steps.append(rows->item(i)->data(Qt::UserRole).toString());
        QSignalBlocker guard(recipient);
        recipient->clear();
        if (!context.empty()) {
            recipient->addItem(Dialog::tr("Choose who gets the existing draft"));
            for (const auto& id : std::as_const(result.steps)) recipient->addItem(id, id);
            if (result.steps.contains(prior)) recipient->setCurrentIndex(recipient->findData(prior));
        }
        show();
    };
    QObject::connect(rows, &QListWidget::itemChanged, &dialog, update);
    QObject::connect(recipient, &QComboBox::currentIndexChanged, &dialog, show);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    update();
    if (dialog.exec() != QDialog::Accepted) return {};
    return result;
}

bool confirmRequirements(QWidget* parent, const WorkflowStep& step, const QString& tree, const QString& description) {
    QDialog dialog(parent);
    dialog.setObjectName("workflowConfirmation");
    dialog.resize(620, 460);
    dialog.setWindowTitle(Dialog::tr("Confirm step"));
    auto* layout = new QVBoxLayout(&dialog);
    layout->addWidget(workflowLabel(Dialog::tr("Check each requirement on saved version %1.").arg(tree)));
    auto* notes = workflowText("workflowEvidence");
    notes->setPlainText(description);
    layout->addWidget(notes);
    auto* list = new QListWidget;
    list->setWordWrap(true);
    list->setObjectName("workflowCriteria");
    layout->addWidget(list);
    QStringList criteria{step.goal};
    if (step.handoff()) {
        if (step.handoff()->role == PartRole::Review)
            criteria << Dialog::tr("I verified that the reviewer was independent of the author and did not edit the files.");
        for (const auto& item : step.handoff()->criteria) criteria << item.text;
    }
    for (const auto& text : criteria) (new QListWidgetItem(text, list))->setCheckState(Qt::Unchecked);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    layout->addWidget(buttons);
    QObject::connect(list, &QListWidget::itemChanged, &dialog, [list, buttons] {
        bool ready = true;
        for (int i = 0; i < list->count(); ++i) ready &= list->item(i)->checkState() == Qt::Checked;
        buttons->button(QDialogButtonBox::Ok)->setEnabled(ready);
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    return dialog.exec() == QDialog::Accepted;
}

}  // namespace

std::optional<AgentWorkflows::Command> AgentWorkflows::primaryCommand() const {
    const auto* step = current();
    if (!step || !step->handoff() || !editable() || dirty_) return {};
    const auto& id = step->id;
    const auto* last = run().last(id);
    if (!last || last->action == Action::Return) return {};
    if (!replyIssues(id).isEmpty()) return Command::Resolve;
    if (last->result.outcome == Outcome::Shared && inbox_.value(id).replies.isEmpty()) return Command::Reply;
    if (last->result.outcome == Outcome::Shared || last->result.outcome == Outcome::Unverified ||
        (!link_->linked(id) && last->action != Action::TakeOver && !confirmations_.contains(id))) return Command::TakeOver;
    const auto proof = evidence_.value(id);
    if (!proof.gaps.isEmpty() && link_->linked(id)) return proof.receipts.isEmpty() ? Command::WorkPlan : Command::Review;
    if (!proof.gaps.isEmpty() && !proof.receipts.isEmpty()) return Command::TakeOver;
    return {};
}

void AgentWorkflows::primary() {
    if (busy()) return;
    if (previewing()) return start();
    if (run().status == Status::Paused) return togglePause();
    if (dirty_) return refresh();
    if (const auto command = primaryCommand()) {
        commands_.value(*command)->trigger();
        return;
    }
    const auto* step = current();
    if (!step || !editable()) return;
    const auto id = step->id;
    if (step->check()) {
        layoutDetails(true);
        details_->setCurrentIndex(1);
        return;
    }
    const auto* last = run().last(id);
    if (!step->handoff()) return confirmStep(id);
    if (!last || last->action == Action::Return) {
        if (!link_->hasStage()) return preparePhase(coordinationProblem(id).isEmpty());
        if (!link_->linked(id)) return notice(tr("Finish this stage before preparing a different assignment."));
        const auto error = link_->prepare(id, sample_.tree);
        if (!error.isEmpty()) {
            notice(error);
            link_->openPlan(id);
        }
        return;
    }
    confirmStep(id);
}

void AgentWorkflows::preparePhase(bool selectedOnly) {
    if (!editable() || busy() || link_->hasStage()) return;
    const auto context = link_->context();
    const auto pick = chooseStage(this, plan_, selected(), selectedOnly, context);
    if (pick.steps.isEmpty()) return;
    refresh([this, pick, text = context.preview()](bool ok) {
        if (!ok || !editable()) return;
        if (text != link_->context().preview()) return notice(tr("The draft changed. Preview the assignments again."));
        const auto error = link_->stage(plan_, pick.steps, pick.recipient);
        if (!error.isEmpty()) return notice(error);
        const auto step = pick.steps.first();
        select(step);
        sampled(snapshot_, verified_);
        if (pick.steps.size() == 1 && board_.rows.value(step).ready()) {
            const auto problem = link_->prepare(step, sample_.tree);
            if (problem.isEmpty()) return;
            notice(problem);
        }
        link_->openPlan(step);
    });
}

void AgentWorkflows::finishStage() {
    if (!link_->canRetire() || busy()) return;
    refresh([this](bool ok) {
        if (!ok) return;
        QStringList items;
        for (const auto& id : link_->steps()) {
            const auto& proof = evidence_.value(id);
            items << QStringLiteral("%1 · %2 · %3").arg(id, workflowStateName(board_.rows.value(id).state), proof.owners.join(", "));
        }
        if (!workflowConfirm(this, tr("Finish this stage"),
                tr("Release these work plan links and local test bindings? Only verified steps on this saved version carry forward. "
                   "Other steps need a new assignment or local takeover.") + '\n' + items.join('\n'))) return;
        link_->retire();
        refresh();
    });
}

void AgentWorkflows::detach() {
    for (const auto& id : link_->steps()) {
        if (confirmations_.contains(id) && board_.rows.value(id).state == State::Complete)
            confirmations_[id].retired = true;
        else confirmations_.remove(id);
    }
    revoke();
}

void AgentWorkflows::takeOver(const QString& id, const QString& tree, Checked done) {
    const bool transferring = static_cast<bool>(done);
    if (!transferring && link_->linked(id) && !link_->canTakeLocally(id)) {
        notice(tr("Use Reassign in the work plan to transfer unfinished items and local test links."));
        link_->openPlan(id);
        return;
    }
    if (!transferring && !workflowConfirm(this, tr("Take over locally"),
        tr("You will verify %1 and its scope here. This clears downstream approval and does not stop an agent.").arg(id),
        details(*plan_.find(id)))) return;
    revoke();
    refresh([this, id, tree, done](bool ok) {
        if (!ok || (!tree.isEmpty() && tree != sample_.tree)) {
            if (done) done(false);
            return;
        }
        session_->prepare(plan_, id, Action::TakeOver, sample_, [this, id, done](const QString& attempt) {
            if (done) return done(!attempt.isEmpty());
            if (attempt.isEmpty()) return notice(tr("Recheck this step and its prerequisites."));
            if (link_->linked(id) && link_->takeLocally(id)) link_->openPlan(id);
            notice(tr("You now own this check. Verify every criterion before confirming the step."));
        });
    });
}

void AgentWorkflows::confirmStep(const QString& id) {
    revoke();
    refresh([this, id](bool ok) {
        if (!ok || !editable() || !board_.rows.value(id).ready()) return;
        const auto proof = evidence_.value(id);
        if (!proof.gaps.isEmpty() || !replyIssues(id).isEmpty()) {
            notice(reasons(*plan_.find(id)).join('\n'));
            if (!proof.gaps.isEmpty() && link_->linked(id)) link_->checkIntegration();
            return;
        }
        const auto tree = sample_.tree;
        const auto report = stepReport(id, proof.usesIntegration);
        const auto summary = details(*plan_.find(id));
        if (!confirmRequirements(this, *plan_.find(id), tree, summary)) return;
        refresh([this, id, tree, proof, report, summary](bool fresh) {
            if (!fresh || tree != sample_.tree || proof != evidence_.value(id) || !replyIssues(id).isEmpty() ||
                report != stepReport(id, proof.usesIntegration) ||
                summary != details(*plan_.find(id))) return notice(tr("Evidence changed. Check this step again."));
            session_->prepare(plan_, id, Action::Confirm, sample_, [this, id, proof, report](const QString& attempt) {
                if (attempt.isEmpty()) return notice(tr("Recheck this step and its prerequisites."));
                const bool retired = !link_->linked(id) && confirmations_.value(id).retired;
                confirmations_.insert(id, {attempt, proof, link_->linked(id), retired, report});
                notice(tr("Verified %1 on the saved version.").arg(id));
            });
        });
    });
}

void AgentWorkflows::returnStep(const QString& id) {
    if (!editable() || !workflowConfirm(this, tr("Request changes"),
            tr("Reopen %1 and its dependents? Only a separately confirmed draft can be sent.").arg(id))) return;
    revoke();
    refresh([this, id](bool ok) {
        if (!ok) return;
        session_->prepare(plan_, id, Action::Return, sample_, [this, id](const QString& key) {
            if (key.isEmpty()) return;
            if (link_->linked(id)) link_->requestChanges(id);
            else notice(tr("Choose the unresolved items in Handoff files and replies, or prepare a new assignment."));
        });
    });
}

void AgentWorkflows::acceptRun() {
    refresh([this](bool ok) {
        if (!ok || !board_.canAccept) return notice(tr("Review the remaining evidence before accepting."));
        const auto tree = sample_.tree;
        const auto report = snapshot_.integration;
        const auto proof = sample_.verified;
        if (!workflowConfirm(this, tr("Accept this version"),
                             tr("Accept all %1 steps on %2? This closes the run without committing or publishing.")
                             .arg(plan_.steps.size()).arg(tree), workflowOutline(plan_))) return;
        refresh([this, tree, proof, report](bool fresh) {
            if (!fresh || !board_.canAccept || sample_.verified != proof || sample_.tree != tree || report != snapshot_.integration)
                return notice(tr("Evidence changed. Review the current version before accepting."));
            revoke();
            session_->accept(plan_, sample_, [this](bool saved) {
                if (saved) notice(tr("Accepted version %1").arg(run().acceptedTree));
            });
        });
    });
}

}  // namespace je
