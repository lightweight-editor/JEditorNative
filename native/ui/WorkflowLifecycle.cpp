#include "ui/AgentWorkflows.h"

#include "core/WorkflowLibrary.h"
#include "core/WorkflowTask.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/WorkflowChoices.h"
#include "ui/WorkflowShareDialog.h"
#include "ui/WorkflowShelf.h"

#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QTreeWidget>

namespace je {

void AgentWorkflows::connectSession() {
    connect(session_, &WorkflowSession::problem, this, &AgentWorkflows::notice);
    connect(session_, &WorkflowSession::changed, this, [this] {
        if (closing_) return;
        if (stopping_ && !session_->busy() && !run().pending() && !session_->needsSave()) {
            stopping_ = false;
            session_->setStatus(Status::Cancelled, [this](bool ok) {
                if (ok) notice(tr("Run cancelled. Existing work and handoffs were kept."));
            });
            return;
        }
        if (checkFinished_ && !busy() && !run().pending() && !session_->needsSave()) {
            checkFinished_ = false;
            if (editable()) return refresh();
        }
        derive();
        render();
    });
    connect(handoff_, &AgentHandoffDialog::receiptsChanged, this, &AgentWorkflows::markDirty);
    connect(link_, &WorkflowLink::endingStage, this, &AgentWorkflows::detach);
    link_->reserve = [this](const QString& id, const QString& tree, WorkflowLink::Resume resume) {
        reserve(id, tree, std::move(resume));
    };
    link_->takeOver = [this](const QString& id, const QString& tree, Checked done) { takeOver(id, tree, std::move(done)); };
}

void AgentWorkflows::connectChecks() {
    connect(checks_, &WorkflowChecks::launchRequested, this, &AgentWorkflows::launch);
    connect(checks_, &WorkflowChecks::settled, this, &AgentWorkflows::settled);
    connect(checks_, &WorkflowChecks::editConfigsRequested, this, &AgentWorkflows::editConfigsRequested);
    connect(checks_, &WorkflowChecks::showTestsRequested, this, [this] {
        revoke();
        hide();
        emit showTestsRequested();
    });
    connect(checks_, &WorkflowChecks::changed, this, [this] {
        if (closing_ || plan_.steps.isEmpty()) return;
        markDirty();
        if (!checks_->busy() && !busy() && !previewing() && !run().pending() && isVisible()) refresh();
    }, Qt::QueuedConnection);
}

bool AgentWorkflows::previewing() const {
    return run().id.isEmpty() && !original_.id.isEmpty();
}

bool AgentWorkflows::editable() const {
    return !closing_ && !stopping_ && !plan_.steps.isEmpty() && session_->writable() &&
           run().status == Status::Active && !session_->needsSave();
}

bool AgentWorkflows::busy() const {
    return closing_ || loading_ || session_->busy();
}

void AgentWorkflows::reset() {
    revoke();
    ++generation_;
    loading_ = false;
    stopping_ = false;
    checkFinished_ = false;
    dirty_ = true;
    plan_ = {};
    original_ = {};
    snapshot_ = {};
    sample_ = {};
    lastStep_.clear();
    evidence_.clear();
    confirmations_.clear();
    verified_.clear();
    inbox_.clear();
    replyErrors_.clear();
    reasons_.clear();
    checks_->reset();
    link_->resetAuthors();
    fillRows();
    tabs_->setTabEnabled(2, false);
    notice({});
}

void AgentWorkflows::loadPlan(const Plan& original, Plan expanded, bool keepBindings) {
    original_ = original;
    plan_ = std::move(expanded);
    checks_->setRun(run().id.isEmpty() ? workflowId() : run().id, plan_, keepBindings);
    fillRows();
    layoutDetails(false);
    tabs_->setTabEnabled(2, true);
    tabs_->setCurrentWidget(page_);
    derive();
    render();
    rows_->setFocus();
}

void AgentWorkflows::preview(const Plan& original) {
    const auto copy = original;
    if (busy() || checks_->busy()) return notice(tr("Wait for the current action to finish."));
    const auto expanded = workflowInputs(this, copy);
    if (!expanded || !leave()) return;
    loadPlan(copy, *expanded);
    notice(checks_->allBound() ? tr("Preview only. Final acceptance still requires your decision.")
                               : tr("Preview only. Choose local check settings before starting. Nothing has run or been pasted."));
}

void AgentWorkflows::openRun(const QString& id) {
    if (id == run().id && session_->writable()) {
        tabs_->setCurrentWidget(page_);
        if (!busy()) refresh();
        return;
    }
    if (!leave()) return;
    session_->open(id, [this](bool ok) {
        if (ok) restore();
    });
}

void AgentWorkflows::restore() {
    if (run().id.isEmpty() || busy()) return;
    loading_ = true;
    workflowTask(this, [library = WorkflowLibrary{config_}, id = run().workflow, digest = run().digest] {
        return library.load(id, digest);
    }, [this, generation = generation_](WorkflowRead read) {
        if (generation != generation_ || closing_) return;
        loading_ = false;
        tabs_->setTabEnabled(2, true);
        tabs_->setCurrentWidget(page_);
        if (!read.plan) {
            notice(read.error);
            render();
            return;
        }
        const auto& original = *read.plan;
        const bool resume = session_->writable() && (run().status == Status::Active || run().status == Status::Paused);
        auto plan = resume ? workflowInputs(this, original) : std::optional<Plan>{original};
        if (!plan) {
            release();
            return;
        }
        loadPlan(original, *plan);
        if (!session_->writable()) notice(tr("Read-only. Close the other writer and reopen this run to take over."));
        else if (run().pending()) notice(tr("An action has no saved result. Check its outcome. Nothing was replayed."));
        else if (resume) notice(tr("Rebind checks and verify the saved evidence. Old receipt numbers are for reference only."));
        else notice(tr("This run is closed. Select a step to inspect its attempts."));
        if (resume) refresh();
    });
}

void AgentWorkflows::start() {
    if (!previewing() || busy()) return;
    if (!checks_->allBound()) {
        notice(checks_->bindingProblem());
        for (const auto& step : std::as_const(plan_.steps)) {
            if (!step.check()) continue;
            select(step.id);
            layoutDetails(true);
            details_->setCurrentIndex(1);
            break;
        }
        return;
    }
    refresh([this](bool ok) {
        if (!ok || !previewing()) return;
        const auto tree = sample_.tree;
        const auto digest = workflowDigest(original_);
        const auto text = tr("Start %1 in %2 on the saved version %3? No handoffs or checks will start automatically.")
                            .arg(plan_.name, project_, tree);
        if (!workflowConfirm(this, tr("Start workflow"), text, workflowOutline(plan_))) return;
        refresh([this, tree, digest](bool fresh) {
            if (!fresh || tree != sample_.tree || !checks_->allBound() || workflowDigest(original_) != digest)
                return notice(tr("The version or bindings changed. Preview again."));
            session_->create(original_, digest, tree, [this](bool created) {
                if (!created) return;
                const auto step = selected();
                loadPlan(original_, plan_, true);
                select(step);
                notice(tr("Run created. Choose a ready step. Each action needs your confirmation."));
            });
        });
    });
}

bool AgentWorkflows::leave() {
    if (busy() || checks_->busy() || session_->needsSave()) {
        notice(tr("Finish the current action or retry saving its result first."));
        return false;
    }
    if (link_->hasStage()) {
        notice(tr("Finish the linked stage in the work plan before switching runs."));
        return false;
    }
    if (!run().id.isEmpty() && !workflowConfirm(this, tr("Close this run"),
            tr("Release the progress file? Reopening requires input values, local bindings and fresh evidence."))) return false;
    if (!session_->release()) {
        notice(tr("A handoff or check is still pending."));
        return false;
    }
    reset();
    return true;
}

void AgentWorkflows::release() {
    if (!leave()) return;
    tabs_->setCurrentIndex(1);
    shelf_->refresh();
}

void AgentWorkflows::togglePause() {
    if (busy() || !session_->writable()) return;
    revoke();
    const bool resume = run().status == Status::Paused;
    if (!resume) checks_->setActive(false);
    session_->setStatus(resume ? Status::Active : Status::Paused, [this, resume](bool ok) {
        if (!ok) return;
        notice(resume ? tr("Resumed. Verify the current version.") : tr("Paused. Existing agents and running programs continue."));
        if (resume) refresh();
    });
}

void AgentWorkflows::cancelRun() {
    if (busy() || !session_->writable()) return;
    if (run().pending() && !checks_->busy()) return notice(tr("Check the pending action before cancelling."));
    const auto title = tr("Cancel workflow");
    const auto hint = tr("Cancel this run? Handoffs, files and external agents will be left in place.");
    bool stop = false;
    if (checks_->busy()) {
        QMessageBox box(QMessageBox::Question, title, hint + '\n' + tr("A local check is running. Choose what to do with it."),
                        QMessageBox::Cancel, this);
        auto* end = box.addButton(tr("Stop my check"), QMessageBox::DestructiveRole);
        auto* keep = box.addButton(tr("Let it finish"), QMessageBox::AcceptRole);
        box.exec();
        if (box.clickedButton() != end && box.clickedButton() != keep) return;
        stop = box.clickedButton() == end;
    } else if (!workflowConfirm(this, title, hint)) return;
    revoke();
    stopping_ = run().pending();
    checks_->setActive(false);
    if (stop) checks_->cancel();
    if (stopping_) {
        notice(tr("Waiting for the current result before cancelling."));
        render();
        return;
    }
    session_->setStatus(Status::Cancelled, [this](bool ok) {
        if (ok) notice(tr("Run cancelled. Existing work and handoffs were kept."));
    });
}

void AgentWorkflows::removeRun() {
    if (busy() || !session_->writable() || session_->needsSave() || link_->hasStage() || checks_->busy()) return;
    if (!workflowConfirm(this, tr("Delete progress"),
        tr("Delete run %1 and all %2 recorded attempts? This keeps templates, project files, external handoffs and receipts.")
        .arg(run().id).arg(run().attempts.size()))) return;
    revoke();
    session_->remove([this](bool ok) {
        if (ok) {
            reset();
            tabs_->setCurrentIndex(1);
            shelf_->refresh();
        }
    });
}

void AgentWorkflows::recover() {
    if (busy() || !session_->writable() || checks_->busy() || !run().pending()) return;
    for (const auto& attempt : run().attempts) {
        if (attempt.result.outcome != Outcome::Pending || session_->authorized(run().id, attempt.id)) continue;
        const auto prompt = tr("Check %1 in the original terminal, report or destination file. "
                              "Mark the outcome unverified? This only permits a new manual attempt.").arg(attempt.step);
        if (workflowConfirm(this, tr("Check uncertain action"), prompt, attempts(attempt.step)))
            session_->settle(run().id, attempt.id, {Outcome::Unverified});
        return;
    }
}

void AgentWorkflows::hideEvent(QHideEvent* event) {
    revoke();
    QDialog::hideEvent(event);
}

void AgentWorkflows::done(int result) {
    revoke();
    QDialog::done(result);
}

bool AgentWorkflows::canLeave() {
    if (!checks_->busy() && !session_->needsSave() && !session_->busy()) return true;
    return workflowConfirm(this, tr("Leave this workflow"),
        tr("The current check or save is unfinished. Closing can stop a local check and leave an uncertain action for review."));
}

void AgentWorkflows::shutdown() {
    closing_ = true;
    ++generation_;
    revoke();
    checks_->setActive(false);
    reject();
}

}  // namespace je
