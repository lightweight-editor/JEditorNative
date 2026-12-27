#include "ui/AgentHandoffDialog.h"

#include "core/ReviewComments.h"
#include "ui/TestsPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

using Kind = HandoffItem::Kind;

struct Reassign : QDialog {
    const HandoffTeam& work;
    const HandoffHistory& history;
    int part;
    QSet<int> remaining;
    const ReviewCommentStore& comments;
    QLineEdit* name = new QLineEdit;
    QCheckBox* self = new QCheckBox(tr("Take over myself"));
    QCheckBox* partial = new QCheckBox(tr("Move selected unfinished criteria"));
    QListWidget* items = new QListWidget;
    QPlainTextEdit* before = new QPlainTextEdit;
    QPlainTextEdit* after = new QPlainTextEdit;
    QLabel* status = new QLabel;
    QPushButton* prepare = nullptr;
    HandoffTeam candidate;
    Reassignment request;
    int destination = -1;

    Reassign(QWidget* parent, const HandoffTeam& team, const HandoffHistory& records, int index, QSet<int> unfinished,
             const ReviewCommentStore& store);
    void addPreview(QVBoxLayout* layout);
    void preview();
    QString effects() const;
    const HandoffPart& prior() const { return work.parts.at(part); }
};

Reassign::Reassign(QWidget* parent, const HandoffTeam& team, const HandoffHistory& records, int index, QSet<int> unfinished,
                   const ReviewCommentStore& store)
    : QDialog(parent), work(team), history(records), part(index), remaining(std::move(unfinished)), comments(store) {
    setWindowTitle(tr("Reassign…"));
    resize(650, 580);
    auto* layout = new QVBoxLayout(this);
    auto* line = new QHBoxLayout;
    name->setObjectName("reassignName");
    name->setPlaceholderText(tr("New part name"));
    name->setText(prior().name);
    self->setObjectName("reassignSelf");
    self->setEnabled(prior().role != PartRole::Self);
    line->addWidget(name, 1);
    line->addWidget(self);
    layout->addLayout(line);
    partial->setObjectName("reassignPartial");
    partial->setEnabled(!remaining.isEmpty() && team.parts.size() < HandoffTeam::kLimit);
    layout->addWidget(partial);
    items->setObjectName("reassignCriteria");
    for (int i = 0; i < work.source.items.size(); ++i) {
        if (remaining.contains(i)) {
            auto* entry = new QListWidgetItem(work.source.items.at(i).body, items);
            entry->setData(Qt::UserRole, i);
            entry->setCheckState(Qt::Unchecked);
        }
    }
    layout->addWidget(items, 1);
    addPreview(layout);
    connect(name, &QLineEdit::textChanged, this, &Reassign::preview);
    connect(self, &QCheckBox::toggled, this, &Reassign::preview);
    connect(partial, &QCheckBox::toggled, this, &Reassign::preview);
    connect(items, &QListWidget::itemChanged, this, &Reassign::preview);
    preview();
}

void Reassign::addPreview(QVBoxLayout* layout) {
    auto* label = new QLabel(tr("Previous scope and remaining work · New scope and linked items"));
    label->setWordWrap(true);
    layout->addWidget(label);
    auto* line = new QHBoxLayout;
    before->setReadOnly(true);
    before->setObjectName("reassignBefore");
    after->setReadOnly(true);
    after->setObjectName("reassignAfter");
    line->addWidget(before);
    line->addWidget(after);
    layout->addLayout(line, 2);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    status->setObjectName("reassignEffects");
    layout->addWidget(status);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    prepare = buttons->addButton(tr("Prepare this part"), QDialogButtonBox::ActionRole);
    prepare->setObjectName("reassignPrepare");
    prepare->setAutoDefault(false);
    connect(prepare, &QPushButton::clicked, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

QString Reassign::effects() const {
    QStringList notes;
    if (work.parts.size() == HandoffTeam::kLimit) {
        notes << tr("All five parts are in use. Move the whole part or cancel.");
    }
    if (destination < 0) {
        notes << tr("Choose unfinished criteria, leave some work behind and use a unique name, or move the whole part.");
        return notes.join(u'\n');
    }
    QStringList waiting;
    for (int i = 0; i < work.parts.size(); ++i) {
        if (i != part && work.dependsOn(i, part)) {
            waiting << work.parts.at(i).name;
        }
    }
    if (!waiting.isEmpty()) {
        notes << tr("Waiting for this part · %1").arg(waiting.join(QStringLiteral(", ")));
    }
    const auto released = history.releasedBy(candidate.receiptNumbers(), !self->isChecked());
    if (request.whole && prior().receipt && !released.contains(prior().receipt)) {
        notes << tr("%1 · #%2 stays in Recent").arg(prior().name).arg(prior().receipt);
    } else if (request.whole && prior().localTests) {
        notes << tr("%1 · Release local test links").arg(prior().name);
    }
    for (int number : released) {
        if (const auto* receipt = history.find(number)) {
            notes << tr("%1 · Release #%2 and its local test links").arg(receipt->terminal).arg(number);
        }
    }
    notes << tr("Recheck confirmations, reviews, tests and delivered answers. Independent parts stay unchanged.");
    if (!self->isChecked()) {
        notes << tr("Ownership changes only after a successful paste.");
    }
    return notes.join(u'\n');
}

void Reassign::preview() {
    items->setVisible(partial->isChecked());
    QSet<int> rows;
    for (int i = 0; i < items->count(); ++i) {
        if (items->item(i)->checkState() == Qt::Checked) {
            rows.insert(items->item(i)->data(Qt::UserRole).toInt());
        }
    }
    const auto role = self->isChecked() ? PartRole::Self : prior().agentRole();
    request = work.transfer(part, name->text(), role, !partial->isChecked(), rows);
    candidate = work;
    destination = candidate.reassign(request, remaining);
    if (destination >= 0) {
        auto& next = candidate.parts[destination];
        for (int row : std::as_const(next.rows)) {
            const auto& item = candidate.source.items.at(row);
            const auto* comment = item.commentId ? comments.find(item.commentId) : nullptr;
            if (comment && comment->handled) {
                next.detached.insert(row);
            }
        }
    }
    const auto* posted = history.find(prior().receipt);
    QStringList previous{prior().name};
    if (posted) {
        previous << posted->terminal << tr("Pasted scope #%1").arg(posted->number) << posted->scope;
    } else {
        previous << work.draft(part).scope();
    }
    if (destination >= 0 && !request.whole) {
        previous << candidate.draft(part).preview();
    }
    before->setPlainText(previous.join(u'\n'));
    after->setPlainText(destination < 0 ? QString() : candidate.draft(destination).preview());
    status->setText(effects());
    prepare->setText(self->isChecked() ? tr("Confirm takeover") : tr("Prepare this part"));
    prepare->setEnabled(destination >= 0);
}

}  // namespace

const HandoffTeam& AgentHandoffDialog::proposedTeam() const {
    return handover_ ? handover_->candidate : team_;
}

QSet<int> AgentHandoffDialog::unfinished(int part, const QString& tree) const {
    const auto& prior = team_.parts.at(part);
    const auto* receipt = history_.find(prior.receipt);
    QSet<int> remaining;
    for (const int row : prior.rows) {
        const auto& item = team_.source.items.at(row);
        if (item.kind != Kind::Criterion) {
            continue;
        }
        const bool linked = !prior.detached.contains(row);
        const auto* comment = linked && item.commentId ? comments_->find(item.commentId) : nullptr;
        const auto node = linked ? prior.target(item.nodeId) : QString();
        const bool passed = !node.isEmpty() && tests_->handoffPassed(prior.testKey(), node, tree);
        const bool manual = (!linked || (!item.commentId && node.isEmpty())) && receipt && !receipt->recheck &&
                            !receipt->missingPoint && receipt->decidedTree == tree &&
                            receipt->decidedRevision == tests_->handoffRevision(prior.receipt) &&
                            receipt->checkedCriteria.contains(prior.criterionIndex.value(row, -1));
        if (tree.isEmpty() || (!manual && !passed && (!comment || !comment->handled))) {
            remaining.insert(row);
        }
    }
    return remaining;
}

QStringList AgentHandoffDialog::handoverEvidence(int part, const QString& tree) const {
    const auto& prior = team_.parts.at(part);
    const int key = prior.testKey();
    QStringList result{tree, QString::number(prior.identity), QString::number(key), tests_->handoffSummary(key),
                       QString::number(tests_->handoffRevision(key))};
    if (const auto* receipt = history_.find(key)) {
        result << receipt->decidedAt.toString(Qt::ISODateWithMs) << receipt->confirmedTree << receipt->inspected.tree;
    }
    const auto pending = unfinished(part, tree);
    for (int i = 0; i < team_.source.items.size(); ++i) {
        if (pending.contains(i)) {
            result << QString::number(i);
        }
        const auto& item = team_.source.items.at(i);
        if (prior.rows.contains(i) && item.kind == Kind::Comment) {
            const auto* comment = comments_->find(item.commentId);
            result << (comment ? QString::number(comment->handled) : QStringLiteral("-"));
            if (comment) {
                result << comment->text << comment->note;
            }
        }
    }
    return result;
}

QString AgentHandoffDialog::assignmentProblem() const {
    // 延遲送達的檔案通知會清除快取。貼入前另取樣比對原版。
    // A delayed file notification clears the cache. Paste rechecks the prepared version on disk.
    if (activeRevision_ != team_.revision() || activeVersion_.isEmpty() || (!teamTree_.isEmpty() && activeVersion_ != teamTree_) ||
        project_ != queue_->project() || (unsaved_ && unsaved_())) {
        return tr("Version changed. Prepare the part again.");
    }
    if (handover_ && handover_->evidence != handoverEvidence(handover_->request.part, activeVersion_)) {
        return tr("Evidence changed. Check acceptance again.");
    }
    if (handover_ && handover_->request.source && !draft_.testIds().isEmpty() &&
        !tests_->canReassignHandoff(handover_->request.source, draft_.testIds())) {
        return tr("This test session is no longer available.");
    }
    return {};
}

void AgentHandoffDialog::reassignPart(int part, const QString& tree) {
    if (tree.isEmpty() || !draft_.empty() || part < 0 || part >= team_.parts.size()) {
        notice_ = tr("Version changed. Prepare the part again.");
        updatePreview();
        return;
    }
    const auto evidence = handoverEvidence(part, tree);
    const auto version = team_.revision();
    const auto work = team_;
    Reassign dialog(this, work, history_, part, unfinished(part, tree), *comments_);
    connect(this, &QDialog::finished, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || dialog.destination < 0) {
        return;
    }
    if (version != team_.revision() || evidence != handoverEvidence(part, tree)) {
        notice_ = tr("Evidence changed. Check acceptance again.");
        updatePreview();
        return;
    }
    Handover preview{dialog.request, std::move(dialog.candidate), dialog.destination, evidence};
    if (dialog.request.role == PartRole::Self) {
        sampleTeam([this, preview, tree](const QString& latest, bool) {
            if (latest == tree) {
                acceptHandover(preview, tree);
            } else {
                notice_ = tr("Version changed. Prepare the part again.");
                updatePreview();
            }
        });
        return;
    }
    handover_ = std::move(preview);
    activePart_ = dialog.destination;
    activeRevision_ = version;
    activeVersion_ = tree;
    draft_ = proposedTeam().draft(activePart_);
    if (dialog.request.source > 0) {
        draft_.source = dialog.request.source;
        draft_.purpose = HandoffPurpose::Return;
        verification_ = tests_->handoffSummary(draft_.source);
        verificationRevision_ = tests_->handoffRevision(draft_.source);
    }
    notice_ = tr("Ownership changes only after a successful paste.");
    populate();
    refreshTargets();
    recipient_->setCurrentIndex(-1);
}

void AgentHandoffDialog::restartEvidence(const Handover& preview) {
    const auto reruns = team_.restartEvidence(preview.request.part, preview.destination, history_, tests_->sessionBoundary());
    for (auto it = reruns.cbegin(); it != reruns.cend(); ++it) {
        tests_->restartHandoff(it.key(), it.value());
    }
}

void AgentHandoffDialog::acceptHandover(const Handover& preview, const QString& tree) {
    const auto& request = preview.request;
    if (project_ != queue_->project() || request.revision != team_.revision() || !draft_.empty() ||
        preview.evidence != handoverEvidence(request.part, tree) || (unsaved_ && unsaved_())) {
        notice_ = tr("Evidence changed. Check acceptance again.");
        updatePreview();
        return;
    }
    const auto ids = preview.candidate.draft(preview.destination).testIds();
    const int key = ids.isEmpty() ? 0 : tests_->localHandoff(request.source, ids);
    if (!ids.isEmpty() && !key) {
        notice_ = tr("This test session is no longer available.");
        updatePreview();
        return;
    }
    const auto local = team_.localTestNumbers();
    team_ = preview.candidate;
    team_.parts[preview.destination].localTests = key;
    restartEvidence(preview);
    releaseHandoffs(history_.reconcile(team_.receiptNumbers()), local);
    notice_ = tr("Taken over. Recheck the new assignment.");
    updatePreview();
}

}  // namespace je
