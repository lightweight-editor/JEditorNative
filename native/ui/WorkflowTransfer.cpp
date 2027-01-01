#include "ui/AgentWorkflows.h"

#include "core/WorkflowTask.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/WorkflowChoices.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>

namespace je {

namespace {

using Dialog = AgentWorkflows;

QString describe(const ReplyItem& item) {
    switch (item.state) {
    case ReplyState::Changed: return Dialog::tr("Changed");
    case ReplyState::Unneeded: return Dialog::tr("No change needed");
    case ReplyState::Clarify: return Dialog::tr("Needs clarification");
    case ReplyState::Blocked: return Dialog::tr("Blocked");
    case ReplyState::Unanswered: return Dialog::tr("Unanswered");
    }
    return {};
}

QStringList exchangeText(const WorkflowExchange& box) {
    QStringList text;
    if (box.replies.isEmpty()) return text;
    text << Dialog::tr("External replies are references only. Verify all results locally.");
    text << box.packagePath << box.source.id + QStringLiteral(" · ") + workflowVersion(box.source.digest) << box.package.tree;
    for (const auto& reply : box.replies) {
        const auto digest = reference(reply).digest;
        text << reply.id + QStringLiteral(" · ") + workflowVersion(digest) + QStringLiteral(" · ")
                    + box.files.key(QString::fromLatin1(digest.toHex()));
    }
    for (const auto& row : compareReplies(box.package, box.replies)) {
        if (row.answers.isEmpty()) continue;
        text << row.original.id + QStringLiteral(" · ") + row.original.text + row.original.path + row.original.node;
        for (const auto& claim : row.answers) {
            const auto& item = claim.item;
            QStringList parts{claim.ref.id, describe(item)};
            if (claim.superseded) parts << Dialog::tr("Superseded");
            if (claim.missing || claim.collision) parts << Dialog::tr("Check the original version");
            if (!item.path.isEmpty()) parts << item.path + ':' + QString::number(item.line);
            if (!item.node.isEmpty()) parts << item.node;
            if (!item.note.isEmpty()) parts << item.note;
            if (!item.observation.isEmpty()) parts << item.observation;
            text << parts.join(QStringLiteral(" · "));
        }
        if (box.decisions.contains(row.original.id)) text << Dialog::tr("Local decision: %1").arg(box.decisions.value(row.original.id));
    }
    return text;
}

bool reviewPacket(QWidget* parent, const WorkflowPacket& packet) {
    QDialog preview(parent);
    preview.setObjectName("workflowPacketPreview");
    preview.setWindowTitle(Dialog::tr("Share handoff draft"));
    preview.resize(680, 540);
    auto* layout = new QVBoxLayout(&preview);
    layout->addWidget(workflowLabel(Dialog::tr("Check the recipient's instructions, input values and saved version below. "
                                               "Only these items are shared. No recipient is contacted.")));
    auto* text = workflowText("workflowPacketText");
    QString content = workflowPacketDraft(packet.package).preview();
    content += QStringLiteral("\n\n") + QString::fromUtf8(encodePackage(packet.package));
    if (packet.sequence) content += QStringLiteral("\n\n") + QString::fromUtf8(encodeSequence(*packet.sequence));
    text->setPlainText(content);
    layout->addWidget(text);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &preview, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &preview, &QDialog::reject);
    return preview.exec() == QDialog::Accepted;
}

QString newFile(QWidget* parent, const QString& title, const QString& suggested) {
    return QFileDialog::getSaveFileName(parent, title, suggested, Dialog::tr("JSON (*.json)"), nullptr,
                                        QFileDialog::DontConfirmOverwrite);
}

}  // namespace

void AgentWorkflows::openHandoff() {
    revoke();
    handoff_->openTransfer();
}

const WorkflowAttempt* AgentWorkflows::lastExport(const QString& id) const {
    return workflowExport(run(), id);
}

QStringList AgentWorkflows::sharedEdits() const {
    QStringList result;
    for (const auto& step : plan_.steps) {
        const auto* work = step.handoff();
        if (work && work->role != PartRole::Review && lastExport(step.id)) result << step.id;
    }
    return result;
}

QStringList AgentWorkflows::integrationIssues() const {
    const auto edits = sharedEdits();
    const bool linked = std::any_of(evidence_.cbegin(), evidence_.cend(), [](const auto& proof) { return proof.usesIntegration; });
    if (edits.size() < 2 && !linked) return {};
    QStringList issues;
    const auto& fresh = snapshot_.freshness;
    if (!snapshot_.integration || !fresh.current()) {
        issues << tr("Refresh the three-worktree comparison before final acceptance.");
        if (snapshot_.sources.size() == 2 && fresh.destination) {
            if (!fresh.left) issues << tr("Recheck changes from %1.").arg(snapshot_.sources.first());
            if (!fresh.right) issues << tr("Recheck changes from %1.").arg(snapshot_.sources.last());
        }
        return issues;
    }
    if (!snapshot_.pending.isEmpty()) issues << tr("Review changes to %1").arg(snapshot_.pending.join(", "));
    if (edits.size() < 2) return issues;
    QSet<QString> sources;
    for (const auto& id : edits) {
        const auto* work = plan_.find(id)->handoff();
        const auto report = snapshot_.forScope(work->scope);
        if (!report) {
            issues << tr("Include the changes for %1 in the comparison.").arg(id);
            continue;
        }
        for (const auto& item : report->items) sources.insert(item.source);
    }
    if (sources.size() < 2) issues << tr("Compare the assigned changes from both source worktrees.");
    return issues;
}

std::optional<IntegrationReport> AgentWorkflows::stepReport(const QString& id, bool native) const {
    const auto* step = plan_.find(id);
    if (!step || !snapshot_.integration) return {};
    if (native) return snapshot_.freshness.current() ? snapshot_.integration : std::nullopt;
    const auto* work = step->handoff();
    if (!work || work->role == PartRole::Review || !lastExport(id)) return {};
    return snapshot_.forScope(work->scope);
}

QString AgentWorkflows::coordinationProblem(const QString& id) const {
    const auto* selected = plan_.find(id);
    if (!selected || !selected->handoff()) return tr("Prepare this assignment in a new stage.");
    const auto& work = *selected->handoff();
    for (const auto& step : plan_.steps) {
        const auto* other = step.handoff();
        if (!other || step.id == id || board_.rows.value(step.id).state == State::Complete) continue;
        if (link_->linked(id) && (link_->linked(step.id) || !run().last(step.id))) continue;
        if (!run().last(step.id) && step.needs.contains(id)) continue;
        const auto conflicts = reviewAssignments(QList<AssignmentScope>{
            {work.scope, work.role == PartRole::Review}, {other->scope, other->role == PartRole::Review}});
        for (const auto& conflict : conflicts) {
            if (conflict.kind == ScopeOverlap::BothProtected || conflict.kind == ScopeOverlap::ReviewOnly) continue;
            return tr("Coordinate the overlap with %1 at %2. Prepare both assignments together or finish the other one first.")
                .arg(step.id, conflict.path);
        }
    }
    return {};
}

bool AgentWorkflows::exportStillMatches(const QString& id, const WorkflowPacket& packet) const {
    if (!editable() || !plan_.find(id) || packet.package.tree != sample_.tree ||
        !coordinationProblem(id).isEmpty()) return false;
    auto step = *plan_.find(id);
    if (!link_->prepareExport(step, sample_.tree).isEmpty()) return false;
    if (packet.sequence && packet.sequence->orders.size() != 3) return false;
    const auto* order = packet.sequence ? &packet.sequence->orders.at(1) : nullptr;
    const auto fresh = workflowPacket(step, sample_.tree, order);
    return fresh.error.isEmpty() && fresh.package.items == packet.package.items;
}

void AgentWorkflows::sendPacket() {
    const auto id = selected();
    if (!current() || !current()->handoff() || !editable()) return;
    revoke();
    refresh([this, id](bool ok) {
        if (!ok || !board_.rows.value(id).ready()) return;
        auto step = *plan_.find(id);
        const auto conflict = coordinationProblem(id);
        if (!conflict.isEmpty()) {
            notice(conflict);
            if (!link_->hasStage()) preparePhase();
            return;
        }
        const auto problem = link_->prepareExport(step, sample_.tree);
        if (!problem.isEmpty()) return notice(problem);
        const auto orders = workflowSequenceSteps(plan_, id);
        const SequencePlan* order = nullptr;
        if (!orders.isEmpty()) {
            bool selected = false;
            const auto name = QInputDialog::getItem(this, tr("Test order attachment"), tr("Include a downstream test order"),
                                                      orders + QStringList{tr("No attachment")}, 0, false, &selected);
            if (!selected) return;
            if (orders.contains(name)) order = &plan_.find(name)->check()->order;
        }
        const auto packet = workflowPacket(step, sample_.tree, order);
        if (!packet.error.isEmpty()) return notice(packet.error);
        if (!reviewPacket(this, packet)) return;
        const auto path = newFile(this, tr("Save a new handoff file"), id + QStringLiteral(".handoff.json"));
        if (path.isEmpty()) return;
        QString attachment;
        if (order) {
            attachment = newFile(this, tr("Save a separate test order"), path + QStringLiteral(".sequence.json"));
            if (attachment.isEmpty()) return;
        }
        writePacket(id, packet, path, attachment);
    });
}

void AgentWorkflows::writePacket(const QString& id, const WorkflowPacket& packet, const QString& path, const QString& attachment) {
    refresh([this, id, packet, path, attachment](bool ok) {
        if (!ok || !board_.rows.value(id).ready() || !exportStillMatches(id, packet))
            return notice(tr("Version changed. Preview the handoff again."));
        session_->prepare(plan_, id, Action::Export, sample_, [this, id, packet, path, attachment](const QString& attempt) {
            const auto key = run().id;
            if (!session_->authorized(key, attempt)) return;
            if (dirty_ || !exportStillMatches(id, packet)) {
                session_->settle(key, attempt, {Outcome::Declined});
                return notice(tr("Version changed. Preview the handoff again."));
            }
            loading_ = true;
            workflowTask(this, [packet, path, attachment] { return writeWorkflowPacket(packet, path, attachment); },
                         [this, key, id, attempt, packet, path](const WorkflowSent& result) {
                if (closing_ || run().id != key) return;
                loading_ = false;
                const bool shared = !result.source.id.isEmpty();
                if (shared) {
                    inbox_[id] = {.source = result.source, .package = packet.package, .packagePath = path};
                    confirmations_.remove(id);
                    replyErrors_.remove(id);
                }
                session_->settle(key, attempt, {shared ? Outcome::Shared : Outcome::Declined, 0, result.source});
                notice(result.error.isEmpty() ? tr("Handoff exported. The receiving window must verify and paste it.") : result.error);
            });
        });
    });
}

void AgentWorkflows::readReply() {
    const auto id = selected();
    const auto* attempt = lastExport(id);
    if (!attempt || !editable()) return;
    const auto source = attempt->result.source;
    auto box = inbox_.value(id);
    if (box.source != source) box = {};
    auto original = box.packagePath;
    if (original.isEmpty()) original = QFileDialog::getOpenFileName(this, tr("Locate the shared handoff"), {}, tr("JSON (*.json)"));
    if (original.isEmpty()) return;
    const auto path = QFileDialog::getOpenFileName(this, tr("Open a reply"), {}, tr("JSON (*.json)"));
    if (path.isEmpty()) return;
    loading_ = true;
    refreshCommands();
    workflowTask(this, [project = project_, box, source, original, path]() mutable {
        const auto problem = box.add(source, original, path, project);
        return std::make_pair(box, problem);
    }, [this, id, source](const auto& result) {
        loading_ = false;
        refreshCommands();
        const auto* active = lastExport(id);
        if (!active || active->result.source != source || !editable()) return;
        if (!result.second.isEmpty()) return notice(result.second);
        if (!workflowConfirm(this, tr("Match this reply"),
                tr("Attach this external reply to %1 for local review? This reopens any earlier decision.").arg(id),
                exchangeText(result.first).join('\n'))) return;
        if (inbox_.value(id).replies != result.first.replies) confirmations_.remove(id);
        inbox_[id] = result.first;
        revoke();
        notice(tr("Reply matched. Check its source, claims and locations before confirming."));
        refresh();
    });
}

void AgentWorkflows::resolveReplies() {
    const auto id = selected();
    if (!inbox_.contains(id) || !editable()) return;
    auto box = inbox_.value(id);
    QDialog dialog(this);
    dialog.setObjectName("workflowReviewReplies");
    dialog.setWindowTitle(tr("Compare replies"));
    dialog.resize(650, 520);
    auto* layout = new QVBoxLayout(&dialog);
    auto* text = workflowText("workflowResponses");
    text->setPlainText(exchangeText(box).join('\n'));
    layout->addWidget(text);
    const auto disputed = box.disputed();
    if (!disputed.isEmpty()) layout->addWidget(workflowLabel(tr("Record what you verified locally for each disagreement. "
                                                               "Leave a reason blank to defer the item.")));
    auto* items = new QComboBox;
    auto* reason = new QLineEdit;
    items->addItems(disputed);
    items->setVisible(!disputed.isEmpty());
    reason->setVisible(!disputed.isEmpty());
    reason->setPlaceholderText(tr("Local decision and reason"));
    reason->setText(box.decisions.value(items->currentText()));
    layout->addWidget(items);
    layout->addWidget(reason);
    connect(items, &QComboBox::currentTextChanged, &dialog, [&](const QString& item) { reason->setText(box.decisions.value(item)); });
    connect(reason, &QLineEdit::textEdited, &dialog, [&](const QString& value) { box.decisions[items->currentText()] = value.trimmed(); });
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* remove = buttons->addButton(tr("Clear links…"), QDialogButtonBox::DestructiveRole);
    connect(remove, &QPushButton::clicked, &dialog, [&] {
        if (workflowConfirm(&dialog, tr("Clear links"), tr("Forget these local links and decisions? Files on disk will stay intact."))) {
            box.forget();
            dialog.accept();
        }
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted || !editable()) return;
    confirmations_.remove(id);
    inbox_[id] = std::move(box);
    revoke();
    refresh();
}

QStringList AgentWorkflows::replyIssues(const QString& id) const {
    auto gaps = inbox_.value(id).gaps();
    if (replyErrors_.contains(id)) gaps.prepend(replyErrors_.value(id));
    return gaps;
}

QStringList AgentWorkflows::replyDetails(const QString& id) const {
    return exchangeText(inbox_.value(id));
}

}  // namespace je
