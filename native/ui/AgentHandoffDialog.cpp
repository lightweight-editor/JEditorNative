#include "ui/AgentHandoffDialog.h"
#include "ui/WorkflowLink.h"

#include "core/PtyProcess.h"
#include "core/ReviewComments.h"
#include "ui/AgentMonitor.h"
#include "ui/ElidingLabel.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"
#include "ui/TestsPanel.h"
#include "ui/SequenceRuns.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <utility>

namespace je {

namespace {

QPushButton* button(const QString& title, const QString& name) {
    auto* result = new QPushButton(title);
    result->setObjectName(name);
    result->setAutoDefault(false);
    return result;
}

QLabel* label(const QString& text = {}) {
    auto* result = new QLabel(text);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    return result;
}

struct Paths {
    QStringList names;
    bool complete = false;
};

Paths changedPaths(const CheckpointStore& store, const Checkpoint& point) {
    if (!store.isValid() || !checkpoints(store).contains(point)) {
        return {};
    }
    QString error;
    bool incomplete = false;
    const QString tree = snapshotTree(store, &error, &incomplete);
    if (tree.isEmpty() || incomplete || !error.isEmpty()) {
        return {};
    }
    const auto changes = compareTrees(store, point.tree, tree, &error);
    Paths result;
    result.complete = error.isEmpty();
    for (const auto& change : changes) {
        result.names.append(change.kind == TreeChange::Kind::Renamed ? change.oldPath + QStringLiteral(" → ") + change.path : change.path);
    }
    return result;
}

}  // namespace

AgentHandoffDialog::AgentHandoffDialog(AgentMonitor* monitor, TerminalPanel* terminals, CheckpointQueue* queue,
                                       ReviewCommentStore* comments, TestsPanel* tests, QWidget* parent)
    : QDialog(parent), monitor_(monitor), terminals_(terminals), queue_(queue), comments_(comments), tests_(tests),
      project_(queue->project()), form_(new QWidget(this)) {
    setWindowTitle(tr("Handoff Draft"));
    setWindowModality(Qt::WindowModal);
    resize(820, 680);
    auto* layout = new QVBoxLayout(this);
    auto* form = new QVBoxLayout(form_);
    form->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(form_, 1);
    auto* projectPath = new ElidingLabel;
    projectPath->setTextFormat(Qt::PlainText);
    projectPath->setText(QDir::toNativeSeparators(project_));
    projectPath->setToolTip(Qt::convertFromPlainText(projectPath->text()));
    form->addWidget(projectPath);
    chooseTeamActions(form);
    createHistory(form);
    auto* row = new QHBoxLayout;
    recipient_ = new QComboBox;
    recipient_->setObjectName(QStringLiteral("handoffRecipient"));
    recipient_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto* refresh = button(tr("Refresh"), QStringLiteral("handoffRefresh"));
    row->addWidget(label(tr("Recipient")));
    row->addWidget(recipient_, 1);
    row->addWidget(refresh);
    form->addLayout(row);
    createEditors(form);
    status_ = label();
    status_->setObjectName(QStringLiteral("handoffStatusMessage"));
    layout->addWidget(status_);
    createActions(layout);
    connect(refresh, &QPushButton::clicked, this, &AgentHandoffDialog::refreshTargets);
    connect(recipient_, &QComboBox::currentIndexChanged, this, &AgentHandoffDialog::updatePreview);
    connect(comments_, &ReviewCommentStore::changed, this, [this] {
        populateHistory();
        updatePreview();
        emit receiptsChanged();
    });
    trackTests();
    connect(this, &QDialog::finished, this, [this] {
        ++generation_;
        setBusy(false);
        if (!team_.parts.isEmpty() || !team_.questions.isEmpty()) {
            emit receiptsChanged();
        }
    });
}

void AgentHandoffDialog::trackTests() {
    connect(tests_->sequences(), &SequenceRuns::changed, this, &AgentHandoffDialog::receiptsChanged);
    connect(tests_, &TestsPanel::handoffTargetReplaced, this, [this](int number, const QString& previous, const QString& next) {
        for (int i = 0; i < team_.parts.size(); ++i) {
            auto& part = team_.parts[i];
            if (part.testKey() != number) {
                continue;
            }
            for (int row : std::as_const(part.rows)) {
                const auto id = team_.source.items.at(row).nodeId;
                if (part.target(id) == previous) {
                    part.replacements.insert(id, next);
                }
            }
            team_.invalidate(i);
        }
        if (auto* receipt = history_.entry(number)) {
            for (auto& criterion : receipt->criteria) {
                if (criterion.nodeId == previous) {
                    criterion.nodeId = next;
                }
            }
        }
    });
    connect(tests_, &TestsPanel::handoffChanged, this, [this](int number) {
        emit receiptsChanged();
        if (isVisible() && (number == draft_.source || history_.current() == history_.find(number))) {
            updateHistory();
            updatePreview();
        }
    });
    connect(tests_, &TestsPanel::runningChanged, this, [this] {
        if (isVisible()) {
            updatePreview();
        }
    });
}

void AgentHandoffDialog::createHistory(QVBoxLayout* layout) {
    historyBar_ = new QWidget;
    auto* rows = new QVBoxLayout(historyBar_);
    rows->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    recent_ = new QComboBox;
    recent_->setObjectName(QStringLiteral("handoffHistory"));
    recent_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    original_ = button({}, QStringLiteral("handoffOriginal"));
    followUps_ = button(tr("Follow-ups…"), QStringLiteral("handoffChildren"));
    changes_ = button(tr("Review Changes"), QStringLiteral("handoffChanges"));
    row->addWidget(label(tr("Recent Handoffs")));
    row->addWidget(recent_, 1);
    row->addWidget(original_);
    row->addWidget(followUps_);
    auto* assessButton = button(tr("Check acceptance…"), QStringLiteral("handoffAssess"));
    connect(assessButton, &QPushButton::clicked, this, &AgentHandoffDialog::assess);
    connect(followUps_, &QPushButton::clicked, this, &AgentHandoffDialog::followUps);
    rows->addLayout(row);
    auto* actions = new QGridLayout;
    result_ = label();
    result_->setObjectName(QStringLiteral("handoffResult"));
    result_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    review_ = button(tr("Ask Another Agent…"), QStringLiteral("handoffReview"));
    return_ = button(tr("Return to Agent…"), QStringLiteral("handoffReturn"));
    actions->addWidget(result_, 0, 0, 2, 1);
    actions->setColumnStretch(0, 1);
    actions->addWidget(changes_, 0, 1);
    actions->addWidget(assessButton, 0, 2);
    actions->addWidget(review_, 1, 1);
    actions->addWidget(return_, 1, 2);
    rows->addLayout(actions);
    layout->addWidget(historyBar_);
    connect(recent_, &QComboBox::currentIndexChanged, this, [this] { selectReceipt(recent_->currentData().toInt()); });
    connect(original_, &QPushButton::clicked, this, [this] { selectReceipt(history_.current()->source); });
    connect(changes_, &QPushButton::clicked, this, [this] {
        if (const auto* receipt = history_.current()) {
            reviewChanges(receipt->number);
        }
    });
    connect(review_, &QPushButton::clicked, this, [this] { startFollowUp(HandoffPurpose::Review); });
    connect(return_, &QPushButton::clicked, this, [this] { startFollowUp(HandoffPurpose::Return); });
}

void AgentHandoffDialog::createEditors(QVBoxLayout* layout) {
    goal_ = new QPlainTextEdit;
    goal_->setObjectName(QStringLiteral("handoffGoal"));
    goal_->setPlaceholderText(tr("What should the agent do?"));
    goal_->setMaximumHeight(fontMetrics().height() * 4);
    layout->addWidget(goal_);
    auto* splitter = new QSplitter;
    items_ = new QListWidget;
    items_->setObjectName(QStringLiteral("handoffItems"));
    items_->setUniformItemSizes(true);
    body_ = new QPlainTextEdit;
    body_->setPlaceholderText(tr("Edit the selected item here."));
    splitter->addWidget(items_);
    splitter->addWidget(body_);
    layout->addWidget(splitter, 2);
    layout->addWidget(label(tr("Preview · Uncheck items to omit them. Only saved files are checkpointed.")));
    preview_ = new QPlainTextEdit;
    preview_->setObjectName(QStringLiteral("handoffPreview"));
    preview_->setReadOnly(true);
    layout->addWidget(preview_, 3);
    connect(goal_, &QPlainTextEdit::textChanged, this, [this] {
        draft_.goal = goal_->toPlainText();
        updatePreview();
    });
    connect(items_, &QListWidget::currentRowChanged, this, [this](int row) {
        const QSignalBlocker block(body_);
        body_->setEnabled(row >= 0);
        const bool fixed = activePart_ >= 0 || (replyGuard_ && !verifyFiles_);
        body_->setReadOnly(fixed || (row >= 0 && draft_.items.at(row).kind == HandoffItem::Kind::Scope));
        body_->setPlainText(row < 0 ? QString() : draft_.items.at(row).body);
    });
    connect(body_, &QPlainTextEdit::textChanged, this, [this] {
        if (const int row = items_->currentRow(); row >= 0) {
            draft_.items[row].body = body_->toPlainText();
            updatePreview();
        }
    });
    connect(items_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        draft_.items[items_->row(item)].included = item->checkState() == Qt::Checked;
        updatePreview();
    });
}

void AgentHandoffDialog::createActions(QVBoxLayout* layout) {
    auto* row = new QHBoxLayout;
    layout->addLayout(row);
    clear_ = button(tr("Clear Draft"), QStringLiteral("handoffClear"));
    copy_ = button(tr("Copy"), QStringLiteral("handoffCopy"));
    paste_ = button(tr("Paste Only"), QStringLiteral("handoffPaste"));
    checkpoint_ = button(tr("Checkpoint and Paste"), QStringLiteral("handoffCheckpoint"));
    auto* keep = button(tr("Keep Draft"), QStringLiteral("handoffKeep"));
    row->addWidget(clear_);
    auto* terms = button(tr("Scope && criteria…"), QStringLiteral("handoffTerms"));
    compare_ = button(tr("Compare again…"), QStringLiteral("handoffCompare"));
    compare_->hide();
    row->addWidget(terms);
    auto* workflows = button(tr("Use workflow…"), QStringLiteral("handoffWorkflow"));
    row->addWidget(workflows);
    connect(workflows, &QPushButton::clicked, this, [this] {
        reject();
        emit workflowRequested();
    });
    row->addWidget(compare_);
    connect(terms, &QPushButton::clicked, this, &AgentHandoffDialog::editTerms);
    connect(compare_, &QPushButton::clicked, this, [this] { reject(); emit compareRequested(); });
    auto* delivery = new QHBoxLayout;
    layout->addLayout(delivery);
    for (auto* action : {copy_, paste_, checkpoint_, keep}) {
        delivery->addWidget(action);
    }
    connect(clear_, &QPushButton::clicked, this, &AgentHandoffDialog::clearDraft);
    connect(copy_, &QPushButton::clicked, this, [this] {
        if (!draft_.includes(HandoffItem::Kind::DebugStop) || (currentStop_ && currentStop_())) {
            QApplication::clipboard()->setText(draft_.preview());
        }
    });
    connect(paste_, &QPushButton::clicked, this, [this] { paste(false); });
    connect(checkpoint_, &QPushButton::clicked, this, [this] { paste(true); });
    connect(keep, &QPushButton::clicked, this, &QDialog::reject);
}

void AgentHandoffDialog::edit() {
    populateHistory();
    populate();
    refreshTargets();
    show();
    if (const auto* receipt = history_.current()) {
        tests_->selectHandoff(receipt->number);
    }
    goal_->setFocus();
}

void AgentHandoffDialog::addComments(const QList<int>& ids) {
    if (activePart_ >= 0 || replyGuard_ || gapsUnchanged_) {
        notice_ = tr("Clear the prepared part before adding items.");
        edit();
        return;
    }
    includeComments(ids);
    edit();
}

void AgentHandoffDialog::includeComments(const QList<int>& ids) {
    for (int id : ids) {
        if (const auto* comment = comments_->find(id); comment && !comment->handled) {
            draft_.addComment(*comment);
        }
    }
}

void AgentHandoffDialog::useWorkflow(const QList<int>& ids, const QString& path) {
    if (activePart_ >= 0 || replyGuard_ || gapsUnchanged_) {
        notice_ = tr("Clear the prepared part before adding items.");
        edit();
        return;
    }
    includeComments(ids);
    if (!path.isEmpty() && handoffFormat::safePath(path))
        draft_.items.append({HandoffItem::Kind::Path, tr("Review this file"), path});
    emit workflowRequested();
}

void AgentHandoffDialog::addFailures(int session, const QList<TestCaseResult>& failures) {
    if (activePart_ >= 0 || replyGuard_ || gapsUnchanged_) {
        notice_ = tr("Clear the prepared part before adding items.");
        edit();
        return;
    }
    if (draft_.purpose == HandoffPurpose::Return) {
        notice_ = tr("Clear the return draft before adding failures from another run.");
    } else if (!tests_->canHandoff(session)) {
        notice_ = tr("This test session is no longer available.");
    } else {
        for (const auto& test : failures) {
            if (!draft_.addFailure(session, test)) {
                notice_ = tr("Use failures from one run. Clear the draft to change runs.");
                break;
            }
        }
    }
    edit();
}

void AgentHandoffDialog::refreshTargets() {
    const QSignalBlocker block(recipient_);
    targets_.clear();
    recipient_->clear();
    const auto* source = history_.find(draft_.source);
    int original = -1;
    for (const auto& agent : monitor_->agents()) {
        const bool sameTerminal = source && agent.terminal == source->terminal;
        if ((!sameTerminal || draft_.purpose != HandoffPurpose::Review) && monitor_->canReceive(agent) &&
            terminals_->terminalNamed(agent.terminal) && eligibleReviewer(agent)) {
            if (sameTerminal && source->agentId == agent.id && (!gapsUnchanged_ || agent.reportsItself())) {
                original = recipient_->count();
            }
            targets_.append(agent);
            recipient_->addItem(QStringLiteral("%1 · %2 · %3").arg(agent.agent, QDir::toNativeSeparators(agent.folder), agent.terminal));
        }
    }
    recipient_->setPlaceholderText(targets_.isEmpty() ? tr("No available recipient") : tr("Choose a recipient"));
    const int preferred = draft_.purpose == HandoffPurpose::Return ? original : (targets_.size() == 1 && activePart_ < 0 ? 0 : -1);
    recipient_->setCurrentIndex(replyGuard_ ? -1 : preferred);
    updatePreview();
}

void AgentHandoffDialog::clearDraft() {
    activePart_ = -1;
    handover_.reset();
    activeRevision_ = 0;
    requestedTarget_.reset();
    gapsUnchanged_ = {};
    activeVersion_.clear();
    replyGuard_ = {};
    onDelivery_ = {};
    verifyFiles_ = {};
    draft_.clear();
    currentStop_ = {};
    comparison_.reset();
    compare_->hide();
    verification_.clear();
    notice_.clear();
    populate();
    refreshTargets();
}

void AgentHandoffDialog::populate() {
    const bool fixed = activePart_ >= 0 || (replyGuard_ && !verifyFiles_);
    findChild<QPushButton*>("handoffTerms")->setEnabled(!fixed && !gapsUnchanged_ && form_->isEnabled());
    const QSignalBlocker block(goal_);
    goal_->setReadOnly(fixed);
    goal_->setPlainText(draft_.goal);
    items_->clear();
    body_->clear();
    body_->setEnabled(false);
    for (const auto& item : std::as_const(draft_.items)) {
        auto* entry = new QListWidgetItem(item.title);
        entry->setToolTip(Qt::convertFromPlainText(item.title));
        entry->setCheckState(item.included ? Qt::Checked : Qt::Unchecked);
        if (activePart_ >= 0 || replyGuard_) {
            entry->setFlags(entry->flags() & ~Qt::ItemIsUserCheckable);
        }
        items_->addItem(entry);
    }
    if (items_->count()) {
        items_->setCurrentRow(0);
    }
    updatePreview();
}

QString AgentHandoffDialog::problem() const {
    if (!sequencesReady()) return tr("Trial expired or changed. Uncheck it or prepare a new observation.");
    if (activePart_ >= 0) {
        const auto error = assignmentProblem();
        if (!error.isEmpty()) {
            return error;
        }
    }
    if (replyGuard_) {
        if (form_->isEnabled() && activeVersion_.isEmpty()) {
            return tr("Save changes and prepare the reply again.");
        }
        const auto changed = replyGuard_();
        if (!changed.isEmpty()) {
            return changed;
        }
    }
    if (draft_.includes(HandoffItem::Kind::DebugStop) && (!currentStop_ || !currentStop_())) {
        return tr("This stop is no longer current. Uncheck it or capture a new stop.");
    }
    if (const auto title = draft_.exceedsLimit(PtyProcess::kInputLimit); !title.isEmpty()) {
        return tr("Paste limit exceeded at %1. Shorten or uncheck it.").arg(title.left(100));
    }
    const auto commentIds = draft_.commentIds();
    const auto testIds = draft_.testIds();
    for (int id : commentIds) {
        if (const auto* comment = comments_->find(id); !comment || comment->handled) {
            return tr("Comment #%1 is closed or unavailable. Uncheck it.").arg(id);
        }
    }
    const bool returning = draft_.purpose == HandoffPurpose::Return;
    const bool hasTests = !testIds.isEmpty();
    for (const auto& criterion : draft_.criteria()) {
        if (criterion.text.trimmed().isEmpty() || (criterion.commentId && !commentIds.contains(criterion.commentId)) ||
            (!criterion.nodeId.isEmpty() && !testIds.contains(criterion.nodeId))) {
            return tr("Check the linked item and enter an expected behavior, or uncheck this criterion.");
        }
    }
    if (hasTests && !returning && !(handover_ && handover_->request.source) && !tests_->canHandoff(draft_.session)) {
        return tr("This test session is no longer available.");
    }
    if (draft_.source && (tests_->handoffRevision(draft_.source) != verificationRevision_ ||
                          tests_->handoffSummary(draft_.source) != verification_)) {
        if (returning && (hasTests || gapsUnchanged_ || activePart_ >= 0)) {
            return tr("Test results changed. Rebuild the return draft.");
        }
        if (std::any_of(draft_.items.cbegin(), draft_.items.cend(), [](const auto& item) {
                return item.included && item.kind == HandoffItem::Kind::Verification;
            })) {
            return tr("Test results changed. Uncheck verification or rebuild the draft.");
        }
    }
    if (gapsUnchanged_ && !draft_.includes(HandoffItem::Kind::Criterion)) {
        return tr("Select at least one issue to return.");
    }
    if (returning && !handover_ && !hasTests && commentIds.isEmpty() && !draft_.includes(HandoffItem::Kind::Criterion)) {
        return tr("Select an unresolved comment or a failing test.");
    }
    return {};
}

void AgentHandoffDialog::updatePreview() {
    const QString text = draft_.preview();
    if (preview_->toPlainText() != text) {
        preview_->setPlainText(text);
    }
    const QString error = problem();
    const bool ready = form_->isEnabled() && !text.isEmpty() && error.isEmpty() && recipient_->currentIndex() >= 0 && !project_.isEmpty();
    const bool guarded = gapsUnchanged_ || draft_.includes(HandoffItem::Kind::DebugStop);
    copy_->setEnabled(form_->isEnabled() && !text.isEmpty() && (!guarded || error.isEmpty()));
    checkpoint_->setEnabled(ready);
    paste_->setEnabled(ready);
    const bool canStart = history_.current() && draft_.empty() && form_->isEnabled();
    review_->setEnabled(canStart);
    return_->setEnabled(canStart && history_.current()->purpose != HandoffPurpose::Review);
    const auto omitted = std::count_if(draft_.items.cbegin(), draft_.items.cend(), [](const auto& item) { return !item.included; });
    QString message = error.isEmpty() ? notice_ : error;
    if (error.isEmpty() && !handover_ && draft_.purpose == HandoffPurpose::Return && recipient_->currentIndex() < 0) {
        if (!gapsUnchanged_) {
            message = tr("Original recipient unavailable. Choose a recipient or copy the preview.");
        } else {
            message = targets_.isEmpty() ? tr("Original recipient unavailable. Reassign this part or copy the preview.")
                                         : tr("Only the terminal is known. Check who is using it before selecting it.");
        }
    }
    if (draft_.source) {
        message = tr("Based on #%1").arg(draft_.source) + (message.isEmpty() ? QString() : QStringLiteral(" · ") + message);
    } else if (history_.current() && !draft_.empty() && message.isEmpty()) {
        message = tr("Clear the draft to start a follow-up.");
    }
    status_->setText(tr("%1 omitted").arg(omitted) + (message.isEmpty() ? QString() : QStringLiteral(" · ") + message));
}

void AgentHandoffDialog::setBusy(bool busy) {
    form_->setEnabled(!busy);
    findChild<QPushButton*>(QStringLiteral("handoffTerms"))->setEnabled(!busy && activePart_ < 0 && !gapsUnchanged_ && (!replyGuard_ || verifyFiles_));
    compare_->setEnabled(!busy);
    clear_->setEnabled(!busy);
    updatePreview();
}

void AgentHandoffDialog::paste(bool checkpoint) {
    if (!problem().isEmpty() || recipient_->currentIndex() < 0 || !form_->isEnabled()) {
        updatePreview();
        return;
    }
    requestedTarget_ = targets_.at(recipient_->currentIndex());
    setBusy(true);
    if (!checkpoint) {
        verifyBeforePaste(std::nullopt);
        return;
    }
    queue_->takeHandoff(this, [this, generation = generation_](std::optional<Checkpoint> point, const QString& error) {
        if (generation != generation_ || !isVisible()) {
            return;
        }
        if (!point || !error.isEmpty()) {
            notice_ = error;
            setBusy(false);
            return;
        }
        verifyBeforePaste(point);
    });
}

void AgentHandoffDialog::verifyBeforePaste(std::optional<Checkpoint> point) {
    if (activePart_ >= 0 || gapsUnchanged_ || replyGuard_) {
        verifyPart(point);
    } else if (comparison_ && draft_.includes(HandoffItem::Kind::Coordination)) {
        validateComparison(point);
    } else {
        verifySource(point);
    }
}

void AgentHandoffDialog::verifySource(std::optional<Checkpoint> point) {
    if (!draft_.source) {
        confirm(point);
        return;
    }
    tests_->checkHandoff(draft_.source, this, [this, generation = generation_, point] {
        if (generation == generation_ && isVisible()) {
            confirm(point);
        }
    });
}

void AgentHandoffDialog::offerValidated(std::optional<Checkpoint> point, std::shared_ptr<WorkflowDelivery> delivery) {
    if (!problem().isEmpty() || recipient_->currentIndex() < 0 || draft_.preview().isEmpty() ||
        requestedTarget_ != targets_.at(recipient_->currentIndex())) {
        notice_ = tr("Nothing pasted. Refresh and check the recipient.");
        setBusy(false);
        return;
    }
    const auto target = targets_.at(recipient_->currentIndex());
    QPointer<TerminalWidget> terminal = terminals_->terminalNamed(target.terminal);
    const bool trial = std::any_of(draft_.items.cbegin(), draft_.items.cend(), [](const auto& item) {
        return item.included && item.sequenceSession;
    });
    const bool guarded = delivery || activePart_ >= 0 || gapsUnchanged_ || replyGuard_;
    const auto tree = delivery ? delivery->tree : guarded ? activeVersion_ : teamTree_;
    const auto text = draft_.preview();
    const auto deliver = [this, guard = QPointer(this), generation = generation_, target, terminal, point, trial, tree, text, delivery] {
        if (!guard || generation != generation_ || !isVisible()) {
            return;
        }
        if (trial && (tree.isEmpty() || tree != teamTree_ || !sequencesReady(tree))) {
            notice_ = tr("Trial expired or changed. Uncheck it or prepare a new observation.");
            setBusy(false);
            return;
        }
        if ((gapsUnchanged_ && !gapsUnchanged_()) || (replyGuard_ && unsaved_ && unsaved_())) {
            notice_ = tr("Evidence changed. Check acceptance again.");
            setBusy(false);
            return;
        }
        if (project_ != queue_->project() || !problem().isEmpty() || draft_.preview() != text ||
            !terminal || terminals_->terminalNamed(target.terminal) != terminal ||
            recipient_->currentIndex() < 0 || targets_.at(recipient_->currentIndex()) != target ||
            !eligibleReviewer(target) || !monitor_->canReceive(target) || (delivery && !delivery->current()) ||
            !terminal->offerText(text)) {
            notice_ = tr("Nothing pasted. Refresh and check the recipient.");
            recipient_->setCurrentIndex(-1);
            setBusy(false);
            return;
        }
        recordPaste(target, point);
        if (delivery) delivery->receipt = history_.current()->number;
        if (onDelivery_) {
            onDelivery_(history_.current()->number);
        }
        clearDraft();
        accept();
        emit pasted(target.terminal);
    };
    monitor_->refreshThen([this, guard = QPointer(this), generation = generation_, trial, guarded, tree, deliver] {
        if (!guard || generation != generation_ || !isVisible()) return;
        if (!trial && !guarded) return deliver();
        sampleTeam([this, tree, deliver](const QString& latest, bool valid) {
            if (latest.isEmpty() || latest != tree || (gapsUnchanged_ && integration_ && !valid)) {
                notice_ = tr("Version changed. Prepare the part again.");
                updatePreview();
                return;
            }
            deliver();
        });
    });
}

void AgentHandoffDialog::includePaths(const Checkpoint& point) {
    auto result = std::make_shared<Paths>();
    queue_->run(this, [result, point](const CheckpointStore& store, const QString&) {
        *result = changedPaths(store, point);
    }, [this, result, generation = generation_] {
        if (generation != generation_) {
            return;
        }
        if (result->complete) {
            notice_ = tr("%1 changed paths since the paste, including changes by others.").arg(result->names.size());
            for (const auto& path : std::as_const(result->names)) {
                draft_.items.append({HandoffItem::Kind::Path, QStringLiteral("- ") + path, {}});
            }
            populate();
        }
        setBusy(false);
    });
}

}  // namespace je
