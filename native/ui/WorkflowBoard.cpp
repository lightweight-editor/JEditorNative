#include "ui/AgentWorkflows.h"

#include "core/WorkflowFormat.h"
#include "core/WorkflowTask.h"
#include "ui/WorkflowChoices.h"

#include <QAction>
#include <QPushButton>
#include <QTreeWidget>
#include <algorithm>

namespace je {

namespace {

struct SourceCheck {
    QString problem;
    QMap<QString, QString> replies = {};
};

QString receiptTitle(const WorkflowAttempt& item) {
    QString extra;
    if (item.result.receipt) extra = QStringLiteral(" · #%1").arg(item.result.receipt);
    if (!item.result.source.id.isEmpty())
        extra = QStringLiteral(" · %1 · %2").arg(item.result.source.id, workflowVersion(item.result.source.digest));
    return workflowActionName(item.action) + QStringLiteral(" · ") + workflowResultName(item.result.outcome) + extra;
}

}  // namespace

void AgentWorkflows::markDirty() {
    if (closing_ || plan_.steps.isEmpty()) return;
    dirty_ = true;
    if (!loading_ && !checks_->busy()) {
        derive();
        render();
    }
}

void AgentWorkflows::refresh(Checked done) {
    if (busy() || plan_.steps.isEmpty()) {
        if (done) done(false);
        return;
    }
    loading_ = true;
    refreshCommands();
    workflowTask(this, [plan = original_, project = project_, inbox = inbox_] {
        SourceCheck check{workflowProblem(plan, project)};
        for (auto it = inbox.cbegin(); it != inbox.cend(); ++it) {
            const auto issue = it->verify(project);
            if (!issue.isEmpty()) check.replies.insert(it.key(), issue);
        }
        return check;
    }, [this, ticket = generation_, done](const SourceCheck& check) {
        if (closing_ || ticket != generation_) return;
        replyErrors_ = check.replies;
        if (!check.problem.isEmpty()) {
            loading_ = false;
            notice(check.problem);
            markDirty();
            if (done) done(false);
            return;
        }
        link_->sample(this, [this, ticket, done](const WorkflowSnapshot& snapshot) {
            if (closing_ || ticket != generation_) return;
            checks_->verify(snapshot.tree, this, [this, ticket, snapshot, done](WorkflowChecks::Results results) {
                if (closing_ || ticket != generation_) return;
                loading_ = false;
                sampled(snapshot, std::move(results));
                if (snapshot.tree.isEmpty()) notice(tr("Save the project and refresh. A complete checkpoint is required."));
                if (done) done(!snapshot.tree.isEmpty());
            });
        });
    });
}

void AgentWorkflows::sampled(WorkflowSnapshot snapshot, WorkflowChecks::Results results) {
    dirty_ = false;
    snapshot_ = std::move(snapshot);
    verified_ = std::move(results);
    sample_.tree = snapshot_.tree;
    evidence_.clear();
    for (const auto& step : plan_.steps) {
        if (link_->linked(step.id)) {
            evidence_.insert(step.id, link_->evidence(step.id, snapshot_));
        } else if (const auto prior = confirmations_.value(step.id); prior.retired) {
            const auto* last = run().last(step.id);
            const bool takenOver = last && last->action == Action::TakeOver;
            evidence_.insert(step.id, link_->recheckRetired(prior.evidence, sample_.tree, takenOver));
        }
    }
    derive();
    render();
}

void AgentWorkflows::derive() {
    sample_.verified.clear();
    WorkflowRun provisional;
    provisional.workflow = plan_.id;
    if (run().id.isEmpty()) {
        board_ = provisional.inspect(plan_, {});
        return;
    }
    for (const auto& step : std::as_const(plan_.steps)) {
        const auto* last = run().last(step.id);
        if (!last || dirty_ || last->tree != sample_.tree) continue;
        if (step.check()) {
            const auto result = verified_.value(step.id);
            if (result.passed && result.attemptId == last->id && result.tree == sample_.tree)
                sample_.verified.insert(last->id);
            continue;
        }
        const auto confirmed = confirmations_.value(step.id);
        if (confirmed.attempt != last->id || last->action != Action::Confirm) continue;
        if (confirmed.report != stepReport(step.id, confirmed.evidence.usesIntegration)) continue;
        if (!replyIssues(step.id).isEmpty()) continue;
        if (link_->linked(step.id) != (confirmed.linked && !confirmed.retired)) continue;
        if (confirmed.evidence != evidence_.value(step.id)) continue;
        sample_.verified.insert(last->id);
    }
    board_ = run().inspect(plan_, sample_);
    if (board_.canAccept && !integrationIssues().isEmpty()) board_.canAccept = false;
}

QStringList AgentWorkflows::reasons(const WorkflowStep& step) const {
    const auto row = board_.rows.value(step.id);
    if (row.state == State::Pending) return {tr("Check the outcome")};
    if (!row.waitingFor.isEmpty()) return {tr("Waiting for %1").arg(row.waitingFor.join(", "))};
    if (previewing()) {
        if (step.check()) return {tr("Bind %1 locally").arg(step.check()->slot)};
        return {tr("Can start first")};
    }
    if (row.state == State::Complete) return {};
    QStringList gaps;
    if (dirty_) gaps << tr("Recheck evidence");
    if (const auto* task = step.check()) {
        auto reason = verified_.value(step.id).reason;
        if (reason.isEmpty()) reason = reasons_.value(step.id);
        if (reason.isEmpty()) reason = tr("Verify %1 locally").arg(task->slot);
        gaps << reason;
    } else if (step.handoff()) {
        gaps.append(replyIssues(step.id));
        gaps.append(evidence_.value(step.id).gaps);
        const auto* prior = run().last(step.id);
        if (!prior) gaps << tr("Prepare a handoff or take over");
        else if (prior->result.outcome == Outcome::Shared) gaps << tr("Match a reply or take over locally");
        else if (prior->result.outcome == Outcome::Unverified) gaps << tr("Locate the original work or take over");
        else if (prior->action == Action::Return) gaps << tr("Review the correction or take over");
        else if (!link_->linked(step.id) && !confirmations_.contains(step.id) && prior->action != Action::TakeOver)
            gaps << tr("Re-establish ownership before confirming");
    }
    if (gaps.isEmpty()) gaps << (row.state == State::Stale ? tr("Recheck evidence") : tr("Confirm step"));
    gaps.removeDuplicates();
    return gaps;
}

QString AgentWorkflows::details(const WorkflowStep& step) const {
    QStringList lines{workflowRequirement(step)};
    const auto gaps = reasons(step);
    if (!gaps.isEmpty()) lines << gaps.join('\n');
    const auto& proof = evidence_.value(step.id);
    if (!proof.owners.isEmpty()) lines << tr("Assigned to %1").arg(proof.owners.join(", "));
    if (const auto* last = run().last(step.id)) lines << receiptTitle(*last);
    lines.append(replyDetails(step.id));
    if (!sample_.tree.isEmpty()) lines << tr("Saved version %1").arg(sample_.tree);
    lines << integrationIssues();
    if (!snapshot_.sources.isEmpty() && (link_->hasStage() || !sharedEdits().isEmpty())) lines << snapshot_.sources.join('\n');
    if (!run().acceptedTree.isEmpty()) lines << tr("Accepted version %1").arg(run().acceptedTree);
    if (previewing() && !link_->context().empty())
        lines << tr("A draft is available. Choose its recipient when preparing assignments.");
    return lines.join(QStringLiteral("\n\n"));
}

QString AgentWorkflows::attempts(const QString& id) const {
    QStringList lines{run().id, QString::fromLatin1(run().digest.toHex())};
    if (!run().initialTree.isEmpty()) lines << tr("Starting version %1").arg(run().initialTree);
    if (!run().acceptedTree.isEmpty()) lines << tr("Accepted version %1").arg(run().acceptedTree);
    for (auto it = run().attempts.crbegin(); it != run().attempts.crend(); ++it) {
        if (!id.isEmpty() && it->step != id) continue;
        lines << it->when.toLocalTime().toString(Qt::ISODateWithMs) + QStringLiteral(" · ") + it->step
              << receiptTitle(*it) << it->id << it->tree << QString();
    }
    return lines.join('\n');
}

void AgentWorkflows::refreshCommands() {
    const auto* step = current();
    const auto id = selected();
    const auto row = board_.rows.value(id);
    const bool idle = !busy() && !checks_->busy() && !session_->needsSave();
    const bool active = editable() && idle && !run().pending();
    const bool ready = active && step && row.ready();
    const bool handoff = step && step->handoff();
    const bool linked = link_->linked(id);
    const bool owner = session_->writable() && !session_->busy() && !session_->needsSave();
    const bool paused = run().status == Status::Paused;
    const bool resuming = owner && paused && idle;
    const auto* last = run().last(id);
    const auto command = primaryCommand();
    rows_->setEnabled(!busy() && !checks_->busy());
    ready_->setEnabled(idle && (previewing() || resuming || ready || (active && dirty_)));
    ready_->setText(previewing() ? tr("&Start…") : paused ? tr("&Resume") : dirty_ ? tr("&Recheck")
                    : command ? commands_.value(*command)->text() : step && step->check() ? tr("&Local checks") : handoff && (!last || last->action == Action::Return)
                    ? tr("&Prepare…") : tr("&Confirm…"));
    accept_->setVisible(!previewing() && run().status == Status::Active);
    accept_->setEnabled(active && board_.canAccept);
    refresh_->setEnabled(idle && !previewing() && !plan_.steps.isEmpty());
    using C = Command;
    const auto allow = [&](C key, bool yes) { commands_.value(key)->setEnabled(yes); };
    const bool hasWork = std::any_of(plan_.steps.cbegin(), plan_.steps.cend(), [](const auto& item) { return item.handoff(); });
    allow(C::Stage, active && hasWork && !link_->hasStage());
    allow(C::WorkPlan, linked && idle);
    allow(C::FinishStage, idle && link_->canRetire());
    allow(C::TakeOver, ready && handoff);
    allow(C::Return, ready && handoff && last);
    allow(C::Review, linked && idle);
    allow(C::Integrate, idle && link_->hasStage());
    allow(C::Share, ready && handoff);
    allow(C::Reply, active && handoff && lastExport(id));
    allow(C::Resolve, active && !inbox_.value(id).replies.isEmpty());
    allow(C::Mcp, active && step && row.state != State::Complete);
    allow(C::Edit, idle && !original_.id.isEmpty());
    allow(C::Copy, idle && !original_.id.isEmpty());
    allow(C::Export, idle && !original_.id.isEmpty());
    allow(C::Recover, owner && idle && run().pending());
    allow(C::Locate, idle && !run().id.isEmpty() && original_.id.isEmpty());
    allow(C::Pause, owner && !loading_ && (paused || editable()));
    commands_.value(C::Pause)->setText(paused ? tr("Resume") : tr("Pause"));
    allow(C::Cancel, owner && !loading_ && !stopping_ && (paused || editable()));
    allow(C::Retry, !session_->busy() && session_->needsSave());
    allow(C::Release, idle);
    allow(C::Remove, idle && owner && !link_->hasStage() && !run().pending());
}

QList<CollaborationIssue> AgentWorkflows::issues() const {
    if (closing_ || run().id.isEmpty() || run().status != Status::Active || !session_->writable()) return {};
    QList<CollaborationIssue> result;
    const auto prefix = QStringLiteral("workflow/") + run().id + '/';
    QMap<QString, qsizetype> shared;
    int order = 0;
    for (const auto& step : plan_.steps) {
        ++order;
        const auto row = board_.rows.value(step.id);
        if (row.state == State::Waiting || row.state == State::Complete) continue;
        const auto gaps = reasons(step);
        const auto title = gaps.isEmpty() ? workflowStateName(row.state) : gaps.first();
        const auto key = prefix + step.id;
        const bool sameCause = dirty_ || (link_->linked(step.id) && link_->issues(step.id).contains(title));
        const auto cause = sameCause ? title : step.check() ? step.check()->slot + '/' + title : QString();
        if (cause.isEmpty() || !shared.contains(cause)) {
            if (!cause.isEmpty()) shared.insert(cause, result.size());
            const auto kind = !sameCause && row.state == State::Ready ? CollaborationKind::Ready : CollaborationKind::Recheck;
            auto label = plan_.name + QStringLiteral(" · ");
            if (cause.isEmpty()) label += step.id + QStringLiteral(" · ");
            result.append({.kind = kind, .key = key, .title = label + title, .order = order});
        }
        auto& issue = result[shared.value(cause, result.size() - 1)];
        issue.affected.insert(order, step.id + QStringLiteral(" · ") + step.goal);
        issue.targets.insert(order, key);
    }
    const auto gaps = integrationIssues();
    if (!gaps.isEmpty()) {
        const auto owners = sharedEdits();
        CollaborationIssue issue{.kind = CollaborationKind::Recheck, .key = prefix + owners.value(0, selected()),
                                 .title = gaps.join(' '), .action = CollaborationAction::Integration};
        for (int i = 0; i < owners.size(); ++i) {
            issue.affected.insert(i, owners.at(i));
            issue.targets.insert(i, prefix + owners.at(i));
        }
        result.append(issue);
    }
    if (result.isEmpty() && board_.canAccept)
        result.append({.kind = CollaborationKind::Ready, .key = QStringLiteral("workflow/") + run().id + '/' + selected(),
                       .title = tr("Review %1 for final acceptance").arg(plan_.name)});
    return result;
}

}  // namespace je
