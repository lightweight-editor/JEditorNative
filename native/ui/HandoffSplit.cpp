#include "ui/AgentHandoffDialog.h"

#include "core/ReviewComments.h"
#include "ui/TestsPanel.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTextDocument>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

using Kind = HandoffItem::Kind;
using Dialog = AgentHandoffDialog;

QString partState(const HandoffTeam& team, int index, const HandoffHistory& history, const QString& tree) {
    const auto& part = team.parts.at(index);
    const auto* receipt = history.find(part.receipt);
    if (part.receipt && !receipt) {
        return Dialog::tr("Source expired");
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
    int prepared = -1;
    int open = 0;
    bool restore = false;
    bool canPrepare;
    enum Column { Item, Owners, State };
    Split(QWidget* parent, const HandoffTeam& work, const HandoffHistory& receipts, const QString& version, bool ready);
    void addTools(QVBoxLayout* layout);
    void addActions(QVBoxLayout* layout);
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
    resize(860, 630);
    auto* layout = new QVBoxLayout(this);
    addTools(layout);
    items->setObjectName("teamItems");
    items->setHeaderLabels({tr("Draft item"), tr("Assigned to"), tr("Link")});
    items->setColumnWidth(Item, 350);
    items->setColumnWidth(Owners, 260);
    for (const auto& item : std::as_const(team.source.items)) {
        const auto label = item.kind == Kind::Criterion ? item.body : item.title;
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
    peers = new QPushButton(tr("Create two independent reviews"));
    peers->setObjectName("teamPeers");
    bar->addWidget(name, 1);
    bar->addWidget(role);
    bar->addWidget(add);
    bar->addWidget(peers);
    layout->addLayout(bar);
    auto* line = new QHBoxLayout;
    parts->setObjectName("teamParts");
    parts->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    goal->setPlaceholderText(tr("Goal for this part"));
    goal->setObjectName("teamGoal");
    line->addWidget(parts, 2);
    line->addWidget(goal, 3);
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
    for (auto* action : {move, manual, confirm, original}) {
        controls->addWidget(action);
    }
    original->setEnabled(canPrepare);
    layout->addLayout(controls);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    commit = buttons->addButton(tr("Prepare this part"), QDialogButtonBox::ActionRole);
    commit->setObjectName("teamPrepare");
    connect(commit, &QPushButton::clicked, this, [this] { prepared = current(); accept(); });
    auto* receipt = buttons->addButton(tr("Open Handoff…"), QDialogButtonBox::ActionRole);
    connect(receipt, &QPushButton::clicked, this, [this] {
        if (current() >= 0 && history.find(team.parts.at(current()).receipt)) {
            open = team.parts.at(current()).receipt;
            accept();
        }
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(move, &QPushButton::clicked, this, &Split::transfer);
    connect(manual, &QPushButton::clicked, this, [this] { team.manual(current(), row()); refresh(); });
    connect(confirm, &QPushButton::clicked, this, [this] {
        auto& part = team.parts[current()];
        part.confirmed = part.confirmed == tree ? QString() : tree;
        refresh();
    });
    connect(original, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, tr("Work plan…"), tr("Discard this plan and restore its original draft?"),
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes) {
            restore = true;
            accept();
        }
    });
    layout->addWidget(buttons);
}

void Split::connectChanges() {
    connect(parts, &QComboBox::currentIndexChanged, this, &Split::select);
    connect(goal, &QLineEdit::textEdited, this, [this](const QString& text) {
        auto& part = team.parts[current()];
        part.goal = text;
        part.confirmed.clear();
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
        parts->addItem(part.name + QStringLiteral(" · ") + role->itemText(static_cast<int>(part.role)));
        if (i != index && index >= 0 && index < team.parts.size()) {
            auto* entry = new QListWidgetItem(part.name, waits);
            entry->setData(Qt::UserRole, i);
            entry->setCheckState(team.parts.at(index).prerequisites.contains(i) ? Qt::Checked : Qt::Unchecked);
        }
    }
    parts->setCurrentIndex(index);
    goal->setEnabled(current() >= 0 && !team.parts.at(current()).receipt);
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
    const bool editable = index >= 0 && !team.parts.at(index).receipt;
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
        lines << partState(team, index, history, tree);
        preview->setPlainText(team.draft(index).preview());
    } else {
        lines << tr("Add a part, then check its items.");
    }
    if (!canPrepare) {
        lines << tr("Clear the draft to prepare a different part.");
    }
    status->setText(lines.join(QStringLiteral(" · ")));
    updateButtons();
}

void Split::updateButtons() {
    const int index = current();
    const int item = row();
    const bool criterion = item >= 0 && team.source.items.at(item).kind == Kind::Criterion;
    peers->setEnabled(criterion && team.parts.size() + 2 <= HandoffTeam::kLimit);
    const bool editable = index >= 0 && !team.parts.at(index).receipt;
    const auto owners = team.owners(item);
    manual->setEnabled(editable && criterion && owners.contains(index));
    move->setEnabled(editable && item >= 0 && std::none_of(owners.cbegin(), owners.cend(), [this](int p) { return team.parts.at(p).receipt; }));
    confirm->setEnabled(false);
    commit->setEnabled(false);
    if (index < 0) {
        return;
    }
    const auto& part = team.parts.at(index);
    const bool ready = !part.rows.isEmpty() && team.blockers(index, history, tree).isEmpty()
                       && std::none_of(part.rows.cbegin(), part.rows.cend(), [&](int i) { return team.missingLink(index, i); });
    confirm->setText(!tree.isEmpty() && part.confirmed == tree ? tr("Withdraw confirmation") : tr("Confirm prerequisite"));
    confirm->setEnabled(ready && !tree.isEmpty() && (part.role == PartRole::Self || history.find(part.receipt)));
    commit->setText(part.receipt ? tr("Reassign unfinished work") : tr("Prepare this part"));
    commit->setEnabled(canPrepare && ready && part.role != PartRole::Self);
}

}  // namespace

void AgentHandoffDialog::chooseTeamActions(QVBoxLayout* layout) {
    auto* line = new QHBoxLayout;
    const auto add = [&](const QString& text, const char* name, auto action) {
        auto* button = new QPushButton(text);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        line->addWidget(button);
        connect(button, &QPushButton::clicked, this, action);
    };
    add(tr("Work plan…"), "handoffTeam", &AgentHandoffDialog::openTeam);
    add(tr("Transfer handoffs…"), "handoffTransfer", &AgentHandoffDialog::openTransfer);
    add(tr("Compare opinions…"), "handoffOpinions", &AgentHandoffDialog::opinions);
    add(tr("Check integration…"), "handoffIntegration", &AgentHandoffDialog::checkTeam);
    add(tr("Questions…"), "handoffQuestions", [this] { clarify({}, {}); });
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
    sampleTeam([this](const QString& tree, bool) { showTeam(tree); });
}

void AgentHandoffDialog::showTeam(const QString& tree, bool splitSequence) {
    const bool starting = team_.source.empty();
    HandoffTeam copy = team_;
    if (starting && !copy.begin(draft_)) {
        notice_ = tr("Start with a draft of comments, tests or criteria.");
        updatePreview();
        return;
    }
    if (starting && splitSequence) seedSequenceParts(copy);
    Split dialog(this, copy, history_, tree, starting || draft_.empty());
    connect(this, &QDialog::finished, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || (dialog.team.parts.isEmpty() && !dialog.restore)) {
        return;
    }
    if (dialog.restore) {
        draft_ = copy.source;
        team_ = {};
        integration_.reset();
        populate();
        refreshTargets();
    } else {
        team_ = std::move(dialog.team);
        if (starting) {
            clearDraft();
        }
        if (dialog.open) {
            selectReceipt(dialog.open);
        } else if (dialog.prepared >= 0) {
            preparePart(dialog.prepared, tree);
        }
    }
    emit receiptsChanged();
}

void AgentHandoffDialog::preparePart(int index, const QString& tree) {
    const auto& part = team_.parts.at(index);
    if (!draft_.empty() || !team_.blockers(index, history_, tree).isEmpty()) {
        return;
    }
    auto assigned = team_.draft(index);
    QStringList notes{part.name};
    if (part.receipt) {
        const auto* receipt = history_.find(part.receipt);
        if (!receipt) {
            notice_ = tr("Source expired");
            updatePreview();
            return;
        }
        notes.append(tr("Previous recipient: %1").arg(receipt->terminal));
        draft_.purpose = HandoffPurpose::Return;
        draft_.source = part.receipt;
        verification_ = tests_->handoffSummary(part.receipt);
        verificationRevision_ = tests_->handoffRevision(part.receipt);
        includeComments(receipt->comments);
        includeUnfinished(*receipt, tree);
        if (draft_.items.isEmpty()) {
            clearDraft();
            notice_ = tr("No open comments or confirmed failing tests to return.");
            updatePreview();
            return;
        }
        draft_.goal = assigned.goal;
        for (const auto& item : std::as_const(assigned.items)) {
            if (item.kind == Kind::Scope) {
                draft_.items.append(item);
            }
        }
    } else {
        draft_ = std::move(assigned);
    }
    activePart_ = index;
    activeVersion_ = tree;
    notice_ = notes.join(QStringLiteral(" · "));
    populate();
    refreshTargets();
    recipient_->setCurrentIndex(-1);
}

bool AgentHandoffDialog::eligibleReviewer(const QString& terminal) const {
    if (activePart_ < 0 || team_.parts.at(activePart_).role != PartRole::Review) {
        return true;
    }
    for (int i = 0; i < team_.parts.size(); ++i) {
        const auto& part = team_.parts.at(i);
        if (i != activePart_ && part.role == PartRole::Review && part.rows.intersects(team_.parts.at(activePart_).rows)) {
            if (const auto* prior = history_.find(part.receipt); prior && prior->terminal == terminal) {
                return false;
            }
        }
    }
    return true;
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
            (activePart_ >= 0 && !team_.blockers(activePart_, history_, tree).isEmpty())) {
            notice_ = tr("Version changed. Prepare the part again.");
            updatePreview();
            return;
        }
        setBusy(true);
        verifySource(point);
    });
}

}  // namespace je
