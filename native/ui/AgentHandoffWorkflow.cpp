#include "ui/AgentHandoffDialog.h"

#include "core/ReviewComments.h"
#include "core/Settings.h"
#include "core/WorktreeComparison.h"
#include "ui/TestsPanel.h"

#include <QComboBox>
#include <QDir>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>

#include <algorithm>

namespace je {

void AgentHandoffDialog::rememberReview(int number, const QString& tree, const QDateTime& when) {
    if (history_.rememberReview(number, tree, when)) {
        updateHistory();
        emit receiptsChanged();
    }
}

void AgentHandoffDialog::inspected(int number, const QString& tree, int unseen, int outside, int reconsider) {
    auto* receipt = history_.entry(number);
    if (receipt && (unseen >= 0 || receipt->inspected.tree != tree)) {
        receipt->inspected = {tree, unseen, outside, reconsider};
        emit receiptsChanged();
    }
}

void AgentHandoffDialog::followUps() {
    QMenu menu(this);
    for (int number : history_.children(history_.current()->number)) {
        menu.addAction(receiptText(*history_.find(number)).replace(u'&', QStringLiteral("&&")), this, [this, number] { selectReceipt(number); });
    }
    menu.exec(followUps_->mapToGlobal(followUps_->rect().bottomLeft()));
}

QList<QPair<int, QString>> AgentHandoffDialog::candidates(const QString& terminal) const {
    QList<QPair<int, QString>> result;
    for (const auto& receipt : history_.retained()) {
        if (terminal.isEmpty() || receipt.terminal != terminal) {
            continue;
        }
        QStringList parts{receiptText(receipt)};
        if (receipt.confirmedAt.isValid()) {
            parts.append(tr("Confirmed %1").arg(receipt.confirmedAt.toString(Qt::ISODate)));
        }
        if (receipt.needsTests()) {
            const QString summary = tests_->handoffSummary(receipt.number);
            parts.append(summary.isEmpty() ? tr("Not verified") : summary);
        }
        result.append({receipt.number, parts.join(QStringLiteral(" · "))});
    }
    return result;
}

void AgentHandoffDialog::openReceipt(int number, bool tests) {
    const auto* receipt = history_.find(number);
    if (!receipt || project_ != queue_->project()) {
        return;
    }
    if (tests) {
        selectReceipt(number);
        if (isVisible()) {
            reject();
        }
        emit testsRequested();
    } else if (receipt->point) {
        reviewChanges(number);
    } else {
        history_.select(number);
        edit();
    }
}

bool AgentHandoffDialog::acceptAddition(const QString& text) {
    if (activePart_ >= 0 || replyGuard_ || gapsUnchanged_) {
        notice_ = tr("Clear the prepared part before adding items.");
        edit();
        return false;
    }
    if (draft_.empty()) {
        return true;
    }
    QMessageBox ask(QMessageBox::Question, tr("Handoff Draft"), tr("Add these items to the current draft?"), QMessageBox::Yes | QMessageBox::Cancel, this);
    ask.setTextFormat(Qt::PlainText);
    ask.setDetailedText(text);
    ask.setDefaultButton(QMessageBox::Cancel);
    return ask.exec() == QMessageBox::Yes;
}

void AgentHandoffDialog::addCoordination(const Coordination& selection) {
    if (selection.items.isEmpty() || !acceptAddition(selection.items.join(QStringLiteral("\n\n")))) {
        return;
    }
    if (comparison_) {
        draft_.items.removeIf([](const HandoffItem& item) { return item.kind == HandoffItem::Kind::Coordination; });
    }
    comparison_ = std::make_shared<Coordination>(selection);
    for (const auto& item : selection.items) {
        draft_.items.append({HandoffItem::Kind::Coordination, tr("Coordinate changes"), item});
    }
    notice_ = tr("Compare %1 and %2. Paste into %3.").arg(selection.leftRoot, selection.rightRoot, project_);
    compare_->show();
    edit();
    recipient_->setCurrentIndex(-1);
}

void AgentHandoffDialog::validateComparison(std::optional<Checkpoint> point) {
    const QString folder = QDir(configDirectory()).filePath(QStringLiteral("checkpoints"));
    const auto valid = std::make_shared<bool>(false);
    queue_->run(this, [selection = comparison_, folder, valid](const CheckpointStore&, const QString&) {
        *valid = coordinationCurrent(*selection, folder);
    }, [this, valid, point, generation = generation_] {
        if (generation != generation_ || !isVisible()) {
            return;
        }
        if (!*valid || project_ != queue_->project()) {
            notice_ = tr("The comparison has changed. Compare again or uncheck the affected items.");
            setBusy(false);
            return;
        }
        verifySource(point);
    });
}

void AgentHandoffDialog::addDebugStop(const QString& text, std::function<bool()> current) {
    if (text.isEmpty() || !acceptAddition(text) || !current()) {
        return;
    }
    expireDebugStop(true);
    currentStop_ = std::move(current);
    draft_.items.append({HandoffItem::Kind::DebugStop, tr("Paused program · sharing does not transfer control"), text});
    edit();
}

void AgentHandoffDialog::expireDebugStop(bool ended) {
    if (draft_.includes(HandoffItem::Kind::DebugStop) && !form_->isEnabled()) {
        ++generation_;
        setBusy(false);
    }
    currentStop_ = {};
    if (ended && draft_.items.removeIf([](const HandoffItem& item) { return item.kind == HandoffItem::Kind::DebugStop; })) {
        populate();
    }
    updatePreview();
}

}  // namespace je
