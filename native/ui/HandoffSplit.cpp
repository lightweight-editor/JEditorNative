#include "ui/AgentHandoffDialog.h"
#include "ui/WorkflowLink.h"

#include "core/ReviewComments.h"
#include "ui/AssignmentReviewDialog.h"
#include "ui/TestsPanel.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTextDocument>
#include <QTreeWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

using Kind = HandoffItem::Kind;
using Dialog = AgentHandoffDialog;

QString partState(const HandoffTeam& team, int index, const HandoffHistory& history, const QString& tree) {
    const auto& part = team.parts.at(index);
    const auto* receipt = history.find(part.receipt);
    if (part.receipt && (!receipt || receipt->missingPoint)) {
        return Dialog::tr("Source expired");
    }
    if (team.scopePending(index)) {
        return Dialog::tr("Scope update needed");
    }
    const auto waiting = team.blockers(index, history, tree);
    if (!waiting.isEmpty()) {
        return Dialog::tr("Waiting for %1").arg(waiting.join(QStringLiteral(", ")));
    }
    if (!part.confirmed.isEmpty()) {
        return part.confirmed == tree ? Dialog::tr("Confirmed") : Dialog::tr("Version changed");
    }
    return receipt ? Dialog::tr("#%1 · %2 · Check manually").arg(part.receipt).arg(receipt->terminal)
                   : Dialog::tr("Ready to start");
}

struct Split : QDialog {
    HandoffTeam team;
    const HandoffHistory& history;
    QString tree;
    QLineEdit* name = new QLineEdit;
    QLineEdit* goal = new QLineEdit;
    QComboBox* role = new QComboBox;
    QComboBox* parts = new QComboBox;
    QTreeWidget* items = new QTreeWidget;
    QListWidget* waits = new QListWidget;
    QPlainTextEdit* preview = new QPlainTextEdit;
    QLabel* status = new QLabel;
    QPushButton* commit = nullptr;
    QPushButton* confirm = nullptr;
    QPushButton* manual = nullptr;
    QPushButton* move = nullptr;
    QPushButton* peers = nullptr;
    QPushButton* scopes = nullptr;
    QPushButton* path = nullptr;
    QPushButton* update = nullptr;
    QPushButton* receipt = nullptr;
    QPushButton* tests = nullptr;
    int prepared = -1;
    int open = 0;
    int transferPart = -1;
    int updatePart = -1;
    bool showTests = false;
    bool end = false;
    bool restore = false;
    bool canPrepare;
    QString links;
    enum Column { Item, Owners, State };
    Split(QWidget* parent, const HandoffTeam& work, const HandoffHistory& receipts, const QString& version, bool ready);
    void addTools(QVBoxLayout* layout);
    void addActions(QVBoxLayout* layout);
    void addPlanActions(QVBoxLayout* layout, QPushButton* original);
    void finish(bool original);
    void reviewScopes(int issue);
    void addScope();
    void connectChanges();
    void select(int index);
    void refresh();
    void updateButtons();
    void transfer();
    void toggleWait(QListWidgetItem* entry);
    int current() const { return parts->currentIndex(); }
    int row() const { return items->indexOfTopLevelItem(items->currentItem()); }
};

Split::Split(QWidget* parent, const HandoffTeam& work, const HandoffHistory& receipts, const QString& version, bool ready)
    : QDialog(parent), team(work), history(receipts), tree(version), canPrepare(ready) {
    setWindowTitle(tr("Work plan…"));
    resize(650, 660);
    auto* layout = new QVBoxLayout(this);
    addTools(layout);
    items->setObjectName("teamItems");
    items->setHeaderLabels({tr("Draft item"), tr("Assigned to"), tr("Link")});
    items->setColumnWidth(Item, 350);
    items->setColumnWidth(Owners, 260);
    for (const auto& item : std::as_const(team.source.items)) {
        const auto label = item.kind == Kind::Criterion || item.kind == Kind::Scope ? item.body : item.title;
        auto* entry = new QTreeWidgetItem(items, {label});
        entry->setToolTip(Item, Qt::convertFromPlainText(item.text()));
    }
    layout->addWidget(items, 3);
    auto* lower = new QHBoxLayout;
    waits->setObjectName("teamDepends");
    preview->setReadOnly(true);
    preview->setObjectName("teamPreview");
    lower->addWidget(waits, 1);
    lower->addWidget(preview, 2);
    layout->addWidget(new QLabel(tr("Wait for checked parts · Draft preview")));
    layout->addLayout(lower, 2);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    addActions(layout);
    connectChanges();
    if (items->topLevelItemCount()) {
        items->setCurrentItem(items->topLevelItem(0));
    }
    select(0);
}

void Split::addTools(QVBoxLayout* layout) {
    auto* bar = new QHBoxLayout;
    name->setPlaceholderText(tr("New part name"));
    name->setObjectName("teamName");
    role->setObjectName("teamRole");
    role->addItems({tr("Fix"), tr("Test"), tr("Review"), tr("My own check")});
    auto* add = new QPushButton(tr("Add part"));
    add->setObjectName("teamAdd");
    peers = new QPushButton(tr("Add two reviewers"));
    peers->setToolTip(tr("Create two independent reviews"));
    peers->setObjectName("teamPeers");
    bar->addWidget(name, 1);
    bar->addWidget(role);
    bar->addWidget(add);
    layout->addLayout(bar);
    auto* line = new QHBoxLayout;
    parts->setObjectName("teamParts");
    parts->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    goal->setPlaceholderText(tr("Goal for this part"));
    goal->setObjectName("teamGoal");
    line->addWidget(parts, 2);
    line->addWidget(goal, 3);
    path = new QPushButton(tr("Add path…"));
    path->setObjectName("teamPath");
    path->setAutoDefault(false);
    line->addWidget(path);
    connect(path, &QPushButton::clicked, this, &Split::addScope);
    layout->addLayout(line);
    connect(add, &QPushButton::clicked, this, [this] {
        if (team.add(name->text(), static_cast<PartRole>(role->currentIndex()))) {
            name->clear();
            select(static_cast<int>(team.parts.size()) - 1);
        } else {
            status->setText(tr("Use a unique name. A plan holds up to five parts."));
        }
    });
    connect(peers, &QPushButton::clicked, this, [this] {
        if (team.addReviewers(row())) {
            select(static_cast<int>(team.parts.size()) - 2);
        }
    });
}

void Split::addActions(QVBoxLayout* layout) {
    auto* controls = new QHBoxLayout;
    move = new QPushButton(tr("Move here"));
    manual = new QPushButton(tr("Make manual"));
    confirm = new QPushButton(tr("Confirm prerequisite"));
    confirm->setObjectName("teamConfirm");
    auto* original = new QPushButton(tr("Restore original draft"));
    original->setObjectName("teamRestore");
    for (auto* action : {move, manual, peers}) {
        controls->addWidget(action);
        action->setAutoDefault(false);
    }
    original->setEnabled(canPrepare);
    layout->addLayout(controls);
    addPlanActions(layout, original);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto* stop = buttons->addButton(tr("End plan…"), QDialogButtonBox::DestructiveRole);
    stop->setObjectName("teamEnd");
    stop->setAutoDefault(false);
    connect(stop, &QPushButton::clicked, this, [this] { finish(false); });
    commit = buttons->addButton(tr("Prepare this part"), QDialogButtonBox::ActionRole);
    commit->setObjectName("teamPrepare");
    connect(commit, &QPushButton::clicked, this, [this] {
        const auto& part = team.parts.at(current());
        if (part.receipt || part.role == PartRole::Self) {
            transferPart = current();
        } else {
            prepared = current();
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(move, &QPushButton::clicked, this, &Split::transfer);
    connect(manual, &QPushButton::clicked, this, [this] { team.manual(current(), row()); refresh(); });
    connect(confirm, &QPushButton::clicked, this, [this] {
        auto& part = team.parts[current()];
        part.confirmed = part.confirmed == tree ? QString() : tree;
        team.changed();
        refresh();
    });
    connect(original, &QPushButton::clicked, this, [this] { finish(true); });
    layout->addWidget(buttons);
}

void Split::finish(bool original) {
    const auto message = original ? tr("Discard this plan and restore its original draft?") : tr("End this work plan?");
    QMessageBox question(QMessageBox::Question, tr("Work plan…"), message, QMessageBox::Yes | QMessageBox::Cancel, this);
    question.setTextFormat(Qt::PlainText);
    question.setInformativeText(links);
    question.setDefaultButton(QMessageBox::Cancel);
    if (question.exec() == QMessageBox::Yes) {
        restore = original;
        end = true;
        accept();
    }
}

void Split::addPlanActions(QVBoxLayout* layout, QPushButton* original) {
    scopes = new QPushButton(tr("Review scopes…"));
    scopes->setObjectName("teamScopes");
    update = new QPushButton(tr("Scope update…"));
    update->setObjectName("teamScopeUpdate");
    receipt = new QPushButton(tr("Open Handoff…"));
    receipt->setObjectName("teamOpen");
    tests = new QPushButton(tr("Handoff tests"));
    tests->setObjectName("teamTests");
    const auto line = [layout](const QList<QPushButton*>& buttons) {
        auto* row = new QHBoxLayout;
        for (auto* button : buttons) {
            row->addWidget(button);
            button->setAutoDefault(false);
        }
        layout->addLayout(row);
    };
    line({scopes, update, confirm});
    line({receipt, tests, original});
    connect(scopes, &QPushButton::clicked, this, [this] { reviewScopes(0); });
    connect(update, &QPushButton::clicked, this, [this] { updatePart = current(); accept(); });
    for (auto* button : {receipt, tests}) {
        connect(button, &QPushButton::clicked, this, [this, button] {
            showTests = button == tests;
            open = team.parts.at(current()).testKey();
            accept();
        });
    }
}

void Split::addScope() {
    bool accepted = false;
    const auto rule = QInputDialog::getText(this, tr("Add path…"), tr("End folders with / and prefix protected paths with !."),
                                            QLineEdit::Normal, {}, &accepted).trimmed();
    if (!accepted) {
        return;
    }
    const int index = team.addScope(current(), rule);
    if (index < 0) {
        status->setText(tr("Use up to %1 relative paths within the project.").arg(HandoffDraft::kMaxRules));
        return;
    }
    if (index == items->topLevelItemCount()) {
        const QSignalBlocker quiet(items);
        auto* entry = new QTreeWidgetItem(items, {rule});
        entry->setToolTip(Item, Qt::convertFromPlainText(team.source.items.at(index).text()));
    }
    items->setCurrentItem(items->topLevelItem(index));
    refresh();
}

void Split::reviewScopes(int issue) {
    if (editAssignmentScopes(this, team, history, issue)) {
        select(current());
    }
}

void Split::connectChanges() {
    connect(parts, &QComboBox::currentIndexChanged, this, &Split::select);
    connect(goal, &QLineEdit::textEdited, this, [this](const QString& text) {
        auto& part = team.parts[current()];
        part.goal = text;
        team.invalidate(current());
        refresh();
    });
    connect(items, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* entry) {
        team.assign(current(), items->indexOfTopLevelItem(entry), entry->checkState(Item) == Qt::Checked);
        refresh();
    });
    connect(items, &QTreeWidget::currentItemChanged, this, &Split::updateButtons);
    connect(waits, &QListWidget::itemChanged, this, &Split::toggleWait);
}

void Split::toggleWait(QListWidgetItem* entry) {
    if (!team.waitFor(current(), entry->data(Qt::UserRole).toInt(), entry->checkState() == Qt::Checked)) {
        const QSignalBlocker block(waits);
        entry->setCheckState(Qt::Unchecked);
        status->setText(tr("This dependency would create a cycle."));
        return;
    }
    refresh();
}

void Split::select(int index) {
    const QSignalBlocker block(parts);
    const QSignalBlocker waiting(waits);
    parts->clear();
    waits->clear();
    for (int i = 0; i < team.parts.size(); ++i) {
        const auto& part = team.parts.at(i);
        const auto suffix = part.receipt ? QStringLiteral(" · #%1").arg(part.receipt) : QString();
        parts->addItem(part.name + QStringLiteral(" · ") + role->itemText(static_cast<int>(part.role)) + suffix);
        if (i != index && index >= 0 && index < team.parts.size()) {
            auto* entry = new QListWidgetItem(part.name, waits);
            entry->setData(Qt::UserRole, i);
            const bool required = team.prerequisites(index).contains(i);
            entry->setCheckState(required ? Qt::Checked : Qt::Unchecked);
            if (required && !team.parts.at(index).prerequisites.contains(i)) {
                entry->setFlags(entry->flags() & ~Qt::ItemIsUserCheckable);
                entry->setText(part.name + QStringLiteral(" · ") + tr("Scope agreement"));
            }
        }
    }
    parts->setCurrentIndex(index);
    goal->setEnabled(current() >= 0 && !team.parts.at(current()).testKey());
    goal->setText(current() < 0 ? QString() : team.parts.at(current()).goal);
    refresh();
}

void Split::transfer() {
    const int index = current();
    const int item = row();
    for (int owner : team.owners(item)) {
        if (owner != index) {
            team.assign(owner, item, false);
        }
    }
    team.assign(index, item, true);
    refresh();
}

void Split::refresh() {
    const QSignalBlocker block(items);
    int free = 0, shared = 0;
    const int index = current();
    const bool editable = index >= 0 && !team.parts.at(index).testKey();
    for (int i = 0; i < items->topLevelItemCount(); ++i) {
        auto* entry = items->topLevelItem(i);
        QStringList labels;
        for (int owner : team.owners(i)) {
            labels.append(team.parts.at(owner).name);
        }
        free += labels.isEmpty();
        shared += labels.size() > 1;
        entry->setText(Owners, labels.join(QStringLiteral(", ")));
        entry->setCheckState(Item, index >= 0 && team.parts.at(index).rows.contains(i) ? Qt::Checked : Qt::Unchecked);
        entry->setFlags(entry->flags().setFlag(Qt::ItemIsUserCheckable, editable));
        entry->setText(State, index >= 0 && team.missingLink(index, i) ? tr("Missing link") : QString());
    }
    QStringList lines{tr("Unassigned: %1 · Shared: %2").arg(free).arg(shared)};
    if (index >= 0) {
        const auto& part = team.parts.at(index);
        if (part.receipt) {
            lines << tr("Kept by the work plan") + QStringLiteral(" #%1").arg(part.receipt);
        }
        lines << partState(team, index, history, tree);
        QStringList content{team.draft(index).preview()};
        if (const auto* posted = history.find(part.receipt)) {
            content << tr("Pasted scope #%1").arg(part.receipt) << posted->scope << team.scopeNotes(index);
            if (part.scopeDelivery && !team.scopePending(index)) {
                content << tr("Agreement pasted as #%1").arg(part.scopeDelivery);
            }
        }
        preview->setPlainText(content.join(u'\n'));
    } else {
        lines << tr("Add a part, then check its items.");
    }
    if (!canPrepare) {
        lines << tr("Clear the draft to prepare a different part.");
    }
    if (const int number = history.nextDeparture()) {
        lines << (history.pinned(number) ? tr("#%1 leaves Recent next but stays in this plan.")
                                        : tr("#%1 leaves Recent on the next paste.")).arg(number);
    }
    status->setText(lines.join(QStringLiteral(" · ")));
    updateButtons();
}

void Split::updateButtons() {
    const int index = current();
    const int item = row();
    const bool criterion = item >= 0 && team.source.items.at(item).kind == Kind::Criterion;
    peers->setEnabled(criterion && team.parts.size() + 2 <= HandoffTeam::kLimit);
    const bool editable = index >= 0 && !team.parts.at(index).testKey();
    const auto owners = team.owners(item);
    path->setEnabled(editable);
    manual->setEnabled(editable && criterion && owners.contains(index));
    move->setEnabled(editable && item >= 0 && std::none_of(owners.cbegin(), owners.cend(), [this](int p) { return team.parts.at(p).testKey(); }));
    scopes->setEnabled(team.parts.size() >= 2);
    update->setEnabled(index >= 0 && canPrepare && team.scopePending(index));
    const auto* posted = index >= 0 ? history.find(team.parts.at(index).receipt) : nullptr;
    receipt->setEnabled(posted != nullptr);
    tests->setEnabled((posted && posted->needsTests()) || (index >= 0 && team.parts.at(index).localTests));
    confirm->setEnabled(false);
    commit->setEnabled(false);
    if (index < 0) {
        return;
    }
    const auto& part = team.parts.at(index);
    const bool ready = !part.rows.isEmpty() && team.blockers(index, history, tree).isEmpty()
                       && std::none_of(part.rows.cbegin(), part.rows.cend(), [&](int i) { return team.missingLink(index, i); });
    confirm->setText(!tree.isEmpty() && part.confirmed == tree ? tr("Withdraw confirmation") : tr("Confirm prerequisite"));
    confirm->setEnabled(ready && !tree.isEmpty() && !team.scopePending(index) &&
                        (part.role == PartRole::Self || (posted && !posted->missingPoint)));
    const bool change = part.receipt || part.role == PartRole::Self;
    commit->setText(change ? tr("Reassign…") : tr("Prepare this part"));
    commit->setEnabled(canPrepare && ready && (!part.receipt || posted));
}

}  // namespace

void AgentHandoffDialog::chooseTeamActions(QVBoxLayout* layout) {
    auto* line = new QHBoxLayout;
    const auto add = [this, &line](const QString& text, const char* name, auto action) {
        auto* button = new QPushButton(text);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        line->addWidget(button);
        connect(button, &QPushButton::clicked, this, action);
    };
    add(tr("Work plan…"), "handoffTeam", &AgentHandoffDialog::openTeam);
    add(tr("Transfer handoffs…"), "handoffTransfer", &AgentHandoffDialog::openTransfer);
    add(tr("Questions…"), "handoffQuestions", [this] { clarify({}, {}); });
    layout->addLayout(line);
    line = new QHBoxLayout;
    add(tr("Compare opinions…"), "handoffOpinions", &AgentHandoffDialog::opinions);
    add(tr("Check integration…"), "handoffIntegration", &AgentHandoffDialog::checkTeam);
    layout->addLayout(line);
}

void AgentHandoffDialog::invalidateTeamReview() {
    if (!teamTree_.isEmpty()) {
        teamTree_.clear();
        emit receiptsChanged();
    }
}

QString AgentHandoffDialog::teamSummary() const {
    QStringList lines;
    for (int i = 0; i < team_.parts.size(); ++i) {
        lines.append(team_.parts.at(i).name + QStringLiteral(" · ") + partState(team_, i, history_, teamTree_));
    }
    for (const auto& item : team_.questions) {
        if (item.answer.isEmpty()) {
            lines << tr("Awaiting clarification: %1").arg(item.question.left(80));
        }
    }
    return lines.join(u'\n');
}

void AgentHandoffDialog::openTeam() {
    openPlan(0);
}

void AgentHandoffDialog::openPlan(int part, int scope, int row) {
    if (!isVisible()) {
        edit();
    }
    if (activePart_ >= 0 || gapsUnchanged_ || replyGuard_) {
        notice_ = tr("Clear the prepared part before adding items.");
        updatePreview();
        return;
    }
    if (team_.source.empty() && (draft_.items.isEmpty() || !problem().isEmpty())) {
        notice_ = tr("Start with a draft of comments, tests or criteria.");
        updatePreview();
        return;
    }
    sampleTeam([this, part, scope, row](const QString& tree, bool) { showTeam(tree, part, scope, row); });
}

QString AgentHandoffDialog::linkSummary(bool project) const {
    QStringList lines;
    const auto released = history_.releasedBy({});
    for (const auto& part : team_.parts) {
        if (part.receipt) {
            const auto label = project || released.contains(part.receipt) ? tr("%1 · Release #%2 and its local test links")
                                                                         : tr("%1 · #%2 stays in Recent");
            lines << label.arg(part.name).arg(part.receipt);
        } else if (part.localTests) {
            lines << tr("%1 · Release local test links").arg(part.name);
        }
    }
    if (project && !team_.parts.isEmpty()) {
        for (const auto& receipt : history_.recent()) {
            if (!history_.pinned(receipt.number)) {
                lines << tr("%1 · Release #%2 and its local test links").arg(receipt.terminal).arg(receipt.number);
            }
        }
    }
    return lines.join(u'\n');
}

void AgentHandoffDialog::showTeam(QString tree, int part, int scope, int row, bool splitSequence) {
    const bool starting = team_.source.empty();
    HandoffTeam copy = team_;
    if (starting && !copy.begin(draft_)) {
        notice_ = tr("Start with a draft of comments, tests or criteria.");
        updatePreview();
        return;
    }
    const auto revision = team_.revision();
    if (starting && splitSequence) seedSequenceParts(copy);
    Split dialog(this, copy, history_, tree, starting || draft_.empty());
    dialog.links = linkSummary(false);
    if (part > 0 && part < copy.parts.size()) {
        dialog.select(part);
    }
    if (row >= 0 && row < dialog.items->topLevelItemCount()) {
        dialog.items->setCurrentItem(dialog.items->topLevelItem(row));
    }
    if (scope >= 0) {
        QTimer::singleShot(0, &dialog, [&dialog, scope] { dialog.reviewScopes(scope); });
    }
    connect(this, &QDialog::finished, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || (dialog.team.parts.isEmpty() && !dialog.end)) {
        return;
    }
    if (project_ != queue_->project() || team_.revision() != revision) {
        notice_ = tr("Version changed. Prepare the part again.");
        updatePreview();
        return;
    }
    if (dialog.end) {
        const auto local = team_.localTestNumbers();
        if (workflow_) workflow_->end();
        team_.finish();
        integration_.reset();
        if (dialog.restore) {
            draft_ = copy.source;
        }
        releaseHandoffs(history_.reconcile({}), local);
        populate();
        refreshTargets();
        return;
    }
    auto apply = [this, revision, tree, starting, work = std::move(dialog.team), openId = dialog.open,
                  showTests = dialog.showTests, prepared = dialog.prepared, transferPart = dialog.transferPart,
                  updatePart = dialog.updatePart](const QString& latest, bool) mutable {
        if (tree != latest || team_.revision() != revision || project_ != queue_->project()) {
            notice_ = tr("Version changed. Prepare the part again.");
            updatePreview();
            return;
        }
        team_ = std::move(work);
        if (starting) {
            clearDraft();
        }
        emit receiptsChanged();
        if (openId) {
            if (openId < 0 && showTests) {
                tests_->selectHandoff(openId);
                reject();
                emit testsRequested();
            } else if (showTests) {
                openReceipt(openId, true);
            } else {
                selectReceipt(openId);
            }
        } else if (prepared >= 0) {
            preparePart(prepared, tree);
        } else if (transferPart >= 0) {
            reassignPart(transferPart, tree);
        } else if (updatePart >= 0) {
            prepareScopeUpdate(updatePart);
        }
    };
    if (tree == teamTree_) apply(tree, false);
    else sampleTeam(std::move(apply));
}

void AgentHandoffDialog::preparePart(int index, const QString& tree) {
    const auto& part = team_.parts.at(index);
    if (part.receipt || !draft_.empty() || !team_.blockers(index, history_, tree).isEmpty()) {
        return;
    }
    draft_ = team_.draft(index);
    if (workflow_) workflow_->addStop(index);
    activePart_ = index;
    activeRevision_ = team_.revision();
    activeVersion_ = tree;
    notice_ = part.name;
    populate();
    refreshTargets();
    recipient_->setCurrentIndex(-1);
}

void AgentHandoffDialog::prepareScopeUpdate(int part) {
    const auto& value = team_.parts.at(part);
    const auto* previous = history_.find(value.receipt);
    if (!previous || !team_.scopePending(part)) {
        return;
    }
    HandoffDraft note;
    note.source = value.receipt;
    note.goal = tr("Scope update for %1").arg(value.name);
    auto effective = team_;
    effective.parts[part].receipt = 0;
    const auto pending = effective.draft(part);
    for (const auto& item : pending.items) {
        if (item.kind == Kind::Scope || item.kind == Kind::Coordination) {
            note.items.append(item);
        }
    }
    if (!value.communicated.isEmpty()) {
        note.items.prepend({Kind::Coordination, tr("This replaces the previous scope agreement."), {}});
    }
    const auto guard = [this, part, number = previous->number, revision = team_.revision()] {
        if (revision != team_.revision() || !team_.scopePending(part)) {
            return tr("Version changed. Prepare the part again.");
        }
        if (recipient_->currentIndex() >= 0) {
            const auto& target = targets_.at(recipient_->currentIndex());
            const auto* receipt = history_.find(number);
            if (!receipt || receipt->terminal != target.terminal || receipt->agentId != target.id) {
                return tr("Choose the original recipient for this part.");
            }
        }
        return QString();
    };
    prepareReturn(std::move(note), guard, [this, part, assignment = previous->number](int number) {
        team_.deliverScope(part, assignment, number);
        emit receiptsChanged();
    });
}

bool AgentHandoffDialog::eligibleReviewer(const AgentSession& agent) const {
    if (gapsUnchanged_) {
        const auto* owner = history_.find(draft_.source);
        return owner && !owner->agentId.isEmpty() && owner->terminal == agent.terminal && owner->agentId == agent.id;
    }
    if (activePart_ < 0) {
        return true;
    }
    if (handover_ && handover_->request.source > 0) {
        const auto* prior = history_.find(handover_->request.source);
        if (!prior || prior->terminal == agent.terminal || (!agent.id.isEmpty() && prior->agentId == agent.id)) {
            return false;
        }
    }
    return proposedTeam().canAssign(activePart_, agent.terminal, agent.id, history_);
}

void AgentHandoffDialog::verifyPart(std::optional<Checkpoint> point) {
    if (verifyFiles_) {
        auto error = std::make_shared<QString>();
        queue_->run(this, [check = verifyFiles_, error](const CheckpointStore&, const QString&) {
            *error = check();
        }, [this, point, error, generation = generation_] {
            if (!isVisible() || generation_ != generation) {
                return;
            }
            if (!error->isEmpty()) {
                notice_ = *error;
                setBusy(false);
                return;
            }
            verifyPartTree(point);
        });
        return;
    }
    verifyPartTree(point);
}

void AgentHandoffDialog::verifyPartTree(std::optional<Checkpoint> point) {
    sampleTeam([this, point](const QString& tree, bool valid) {
        if ((unsaved_ && unsaved_()) || tree.isEmpty() || tree != activeVersion_ || (gapsUnchanged_ && integration_ && !valid) ||
            (activePart_ >= 0 && !proposedTeam().blockers(activePart_, history_, tree).isEmpty())) {
            notice_ = tr("Version changed. Prepare the part again.");
            updatePreview();
            return;
        }
        setBusy(true);
        verifySource(point);
    });
}

}  // namespace je
