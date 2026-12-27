#include "ui/AgentHandoffDialog.h"

#include "core/ReviewComments.h"
#include "ui/TestsPanel.h"

#include <QComboBox>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>

#include <algorithm>

namespace je {

QString AgentHandoffDialog::receiptText(const HandoffReceipt& receipt) const {
    const auto open = std::count_if(receipt.activeComments().cbegin(), receipt.activeComments().cend(), [this](int id) {
        const auto* comment = comments_->find(id);
        return comment && !comment->handled;
    });
    return tr("#%1 · %2 · %3 · %4 open comments")
        .arg(QString::number(receipt.number), receipt.time.toString(Qt::ISODate), receipt.terminal, QString::number(open));
}

void AgentHandoffDialog::fillRecent(QMenu* menu, const QString& terminal) {
    if (!history_.current()) {
        menu->addAction(tr("No recent handoffs"))->setEnabled(false);
        return;
    }
    for (const auto& receipt : history_.recent()) {
        auto* entry = menu->addMenu(receiptText(receipt).replace(u'&', QStringLiteral("&&")));
        const int number = receipt.number;
        if (receipt.terminal == terminal) {
            QFont font = entry->menuAction()->font();
            font.setBold(true);
            entry->menuAction()->setFont(font);
        }
        entry->addAction(tr("Open Handoff…"), this, [this, number] {
            if (project_ == queue_->project() && history_.select(number)) {
                edit();
            }
        });
        auto* review = entry->addAction(receipt.point ? tr("Review Changes") : tr("No checkpoint for this handoff"),
                                        this, [this, number] { reviewChanges(number); });
        review->setEnabled(receipt.point.has_value());
    }
}

void AgentHandoffDialog::populateHistory() {
    const QSignalBlocker block(recent_);
    recent_->clear();
    for (const auto& receipt : history_.recent()) {
        recent_->addItem(receiptText(receipt), receipt.number);
    }
    updateHistory();
}

void AgentHandoffDialog::selectReceipt(int number) {
    if (history_.select(number)) {
        tests_->selectHandoff(number);
        updateHistory();
        updatePreview();
    }
}

void AgentHandoffDialog::updateHistory() {
    const auto* receipt = history_.current();
    historyBar_->setVisible(receipt != nullptr);
    if (!receipt) {
        return;
    }
    const QSignalBlocker block(recent_);
    recent_->setCurrentIndex(recent_->findData(receipt->number));
    recent_->setPlaceholderText(receiptText(*receipt));
    recent_->setToolTip(receiptText(*receipt));
    original_->setVisible(receipt->source != 0);
    original_->setText(tr("Back to #%1").arg(receipt->source));
    original_->setEnabled(history_.find(receipt->source) != nullptr);
    followUps_->setVisible(!history_.children(receipt->number).isEmpty());
    changes_->setEnabled(receipt->point.has_value());
    QStringList notes;
    if (history_.pinned(receipt->number)) {
        notes << tr("Kept by the work plan");
    }
    if (receipt->confirmedAt.isValid()) {
        notes.append(tr("Confirmed %1").arg(receipt->confirmedAt.toString(Qt::ISODate)));
    }
    const auto missing = std::count_if(receipt->activeComments().cbegin(), receipt->activeComments().cend(),
                                       [this](int id) { return !comments_->find(id); });
    if (missing) {
        notes.append(tr("%1 comments no longer available").arg(missing));
    }
    if (!receipt->point || receipt->missingPoint) {
        notes.append(tr("No checkpoint for this handoff"));
    }
    if (receipt->source && !history_.find(receipt->source)) {
        notes.append(tr("Original handoff no longer available"));
    }
    const QString summary = tests_->handoffSummary(receipt->number);
    if (!summary.isEmpty()) {
        notes.append(summary);
    }
    result_->setText(notes.join(QStringLiteral(" · ")));
}

void AgentHandoffDialog::reviewChanges(int number) {
    const auto* receipt = history_.find(number);
    if (!receipt || !receipt->point || project_ != queue_->project()) {
        return;
    }
    selectReceipt(number);
    const auto selected = *receipt;
    if (isVisible()) {
        reject();
    }
    emit reviewRequested(selected);
}

void AgentHandoffDialog::releaseHandoffs(QList<int> released, const QList<int>& previousLocal) {
    const auto current = team_.localTestNumbers();
    for (int key : previousLocal) {
        if (!current.contains(key)) {
            released.append(key);
        }
    }
    for (int number : std::as_const(released)) {
        tests_->forgetHandoff(number);
    }
    if (!released.isEmpty() && history_.current()) {
        tests_->selectHandoff(history_.current()->number);
    }
    populateHistory();
    emit receiptsChanged();
}

void AgentHandoffDialog::recordPaste(const AgentSession& target, const std::optional<Checkpoint>& point) {
    const auto local = team_.localTestNumbers();
    if (handover_) {
        team_ = std::move(handover_->candidate);
    }
    HandoffReceipt receipt{.source = draft_.source,
                           .purpose = draft_.purpose,
                           .terminal = target.terminal,
                           .agentId = target.id,
                           .time = QDateTime::currentDateTime(),
                           .comments = draft_.commentIds(),
                           .point = point,
                           .scope = draft_.scope(),
                           .criteria = draft_.criteria(),
                           .hasTests = !draft_.testIds().isEmpty()};
    const auto released = history_.recordAndReconcile(std::move(receipt), team_.receiptNumbers(), activePart_);
    const int number = history_.current()->number;
    if (activePart_ >= 0) {
        team_.posted(activePart_, number);
    }
    if (handover_ && handover_->request.source && !draft_.testIds().isEmpty()) {
        tests_->reassignHandoff(number, handover_->request.source, draft_.testIds());
    } else if (draft_.purpose == HandoffPurpose::Return && !draft_.testIds().isEmpty()) {
        tests_->inheritHandoff(number, draft_.source, draft_.testIds());
    } else {
        tests_->setHandoff(number, draft_.session, draft_.testIds());
    }
    if (handover_) restartEvidence(*handover_);
    releaseHandoffs(released, local);
}

void AgentHandoffDialog::startFollowUp(HandoffPurpose purpose) {
    const auto* receipt = history_.current();
    if (!receipt || !draft_.empty() || !form_->isEnabled()) {
        return;
    }
    const int number = receipt->number;
    setBusy(true);
    tests_->checkHandoff(number, this, [this, number, generation = generation_, purpose] {
        if (generation != generation_ || !isVisible()) {
            return;
        }
        const auto* source = history_.find(number);
        if (!source || !draft_.empty()) {
            setBusy(false);
        } else if (purpose == HandoffPurpose::Return && !source->criteria.isEmpty()) {
            inspectSavedTree([this, number, purpose](const QString& tree) {
                if (const auto* current = history_.find(number); current && draft_.empty()) {
                    prepareFollowUp(*current, purpose, tree);
                }
            });
        } else {
            prepareFollowUp(*source, purpose);
        }
    });
}

void AgentHandoffDialog::includeUnfinished(const HandoffReceipt& receipt, const QString& tree) {
    for (int i = 0; i < receipt.criteria.size(); ++i) {
        if (!receipt.activeCriterion(i)) continue;
        const auto& criterion = receipt.criteria.at(i);
        bool done = !receipt.recheck && !receipt.missingPoint && !tree.isEmpty() && tree == receipt.decidedTree &&
                    receipt.checkedCriteria.contains(i);
        if (criterion.commentId) {
            const auto* comment = comments_->find(criterion.commentId);
            done = comment && comment->handled;
        } else if (!criterion.nodeId.isEmpty()) {
            done = tests_->handoffPassed(receipt.number, criterion.nodeId, tree);
        }
        if (!done) {
            draft_.items.append({HandoffItem::Kind::Criterion, tr("Acceptance criterion"), criterion.text});
        }
    }
    const auto failures = tests_->handoffFailures(receipt.number);
    for (const auto& test : failures) {
        draft_.addRetestFailure(test);
    }
}

void AgentHandoffDialog::prepareFollowUp(const HandoffReceipt& receipt, HandoffPurpose purpose, const QString& tree) {
    draft_.source = receipt.number;
    draft_.purpose = purpose;
    includeComments(receipt.activeComments());
    verification_ = tests_->handoffSummary(receipt.number);
    verificationRevision_ = tests_->handoffRevision(receipt.number);
    const bool review = purpose == HandoffPurpose::Review;
    if (!review) {
        includeUnfinished(receipt, tree);
        if (draft_.items.isEmpty()) {
            draft_.clear();
            notice_ = tr("No open comments or confirmed failing tests to return.");
            setBusy(false);
            return;
        }
    }
    draft_.goal = review ? tr("Review the changes for compatibility and regressions.") : tr("Please fix these remaining issues.");
    draft_.items.append({HandoffItem::Kind::Verification, tr("Handoff tests"), verification_.isEmpty() ? tr("Not verified") : verification_});
    notice_ = review ? tr("Changed paths unavailable. No other baseline was used.") : QString();
    populate();
    refreshTargets();
    if (review && receipt.point) {
        includePaths(*receipt.point);
    } else {
        setBusy(false);
    }
}

}  // namespace je
