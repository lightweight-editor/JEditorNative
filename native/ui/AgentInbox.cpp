#include "ui/AgentPanel.h"

#include "ui/AgentMonitor.h"
#include "ui/AgentWatch.h"
#include "ui/IconButton.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QStyle>
#include <QTabWidget>
#include <QTextDocument>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

enum Filter { Project, Worktree, Agent, Reason };
using Phase = AgentSession::Phase;

class PendingList final : public QListWidget {
public:
    using QListWidget::QListWidget;

protected:
    void keyPressEvent(QKeyEvent* event) override {
        const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
        if (!enter || (event->modifiers() != Qt::NoModifier && event->modifiers() != Qt::KeypadModifier)) {
            QListWidget::keyPressEvent(event);
            return;
        }
        event->accept();
        if (!event->isAutoRepeat() && currentItem()) {
            emit itemActivated(currentItem());
        }
    }
};

void refill(QComboBox* box, QStringList values) {
    const QString before = box->currentData().toString();
    if (!before.isEmpty()) {
        values.append(before);
    }
    values.removeDuplicates();
    values.sort();
    const QSignalBlocker quiet(box);
    while (box->count() > 1) {
        box->removeItem(1);
    }
    for (const auto& value : values) {
        box->addItem(value, value);
    }
    box->setCurrentIndex(before.isEmpty() ? 0 : box->findData(before));
    box->setToolTip(box->currentText());
}

QMenu* buttonMenu(QToolButton* button) {
    auto* menu = new QMenu(button);
    button->setMenu(menu);
    button->setPopupMode(QToolButton::InstantPopup);
    return menu;
}

}  // namespace

QWidget* AgentPanel::createPending() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    nothingPending_ = new QLabel(page);
    nothingPending_->setContentsMargins(toolBarMargins());
    nothingPending_->setAlignment(Qt::AlignTop);
    nothingPending_->setWordWrap(true);
    pending_ = new PendingList(page);
    pending_->setObjectName(QStringLiteral("agentPending"));
    pending_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    pending_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(pending_, &QListWidget::customContextMenuRequested, this, &AgentPanel::pendingMenu);
    layout->addLayout(pendingActions(page));
    teamButton_ = new QToolButton(page);
    teamButton_->setObjectName(QStringLiteral("pendingTeam"));
    teamButton_->setAutoRaise(true);
    teamButton_->hide();
    connect(teamButton_, &QToolButton::clicked, this, &AgentPanel::teamRequested);
    layout->addWidget(teamButton_);
    layout->addWidget(hidden_);
    layout->addWidget(nothingPending_, 1);
    layout->addWidget(pending_, 1);
    collaboration_ = createCollaboration(page);
    layout->addWidget(collaboration_, 2);
    const auto open = [this](const QListWidgetItem* item) {
        const QString turn = item->data(Qt::UserRole).toString();
        const QList<AgentSession> queue = monitor_->needYou();
        for (const AgentSession& agent : queue) {
            if (agent.turn() == turn) {
                emit pendingRequested(agent);
                return;
            }
        }
        showPending();
    };
    connect(pending_, &QListWidget::itemActivated, this, open);
    if (!pending_->style()->styleHint(QStyle::SH_ItemView_ActivateItemOnSingleClick, nullptr, pending_)) {
        connect(pending_, &QListWidget::itemClicked, this, open);
    }
    connect(pending_, &QListWidget::currentRowChanged, this, &AgentPanel::updatePendingActions);
    connect(pages_, &QTabWidget::currentChanged, this, &AgentPanel::refreshHandoffs);
    connect(monitor_, &AgentMonitor::changed, this, &AgentPanel::showPending, Qt::QueuedConnection);
    connect(watch_, &AgentWatch::scanned, this, &AgentPanel::showPending);
    return page;
}

QWidget* AgentPanel::pendingFilters(QWidget* page) {
    auto* form = new QWidget(page);
    auto* layout = new QGridLayout(form);
    layout->setContentsMargins(toolBarMargins());
    layout->setSpacing(toolBarSpacing());
    grouping_ = new QComboBox(form);
    grouping_->setObjectName(QStringLiteral("pendingGroup"));
    grouping_->addItem(tr("Shortcut order"));
    const auto filter = [this, form, layout](const QString& title, const QString& name, int field) {
        auto* box = new QComboBox(form);
        box->setObjectName(name);
        box->setAccessibleName(title);
        box->addItem(title);
        grouping_->addItem(title);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        constexpr int columns = 2;
        layout->addWidget(box, field / columns, field % columns);
        filters_.append(box);
        connect(box, &QComboBox::currentIndexChanged, this, &AgentPanel::showPending);
    };
    filter(tr("Project"), QStringLiteral("pendingProject"), Project);
    filter(tr("Worktree"), QStringLiteral("pendingWorktree"), Worktree);
    filter(tr("Agent"), QStringLiteral("pendingAgent"), Agent);
    filter(tr("Reason"), QStringLiteral("pendingReason"), Reason);
    for (const auto& name : {tr("This project"), tr("Other projects")}) {
        filters_[Project]->addItem(name, name);
    }
    for (const auto& name : {tr("Waiting for approval"), tr("Done")}) {
        filters_[Reason]->addItem(name, name);
    }
    layout->addWidget(new QLabel(tr("Group by"), form), 2, 0);
    layout->addWidget(grouping_, 2, 1);
    connect(grouping_, &QComboBox::currentIndexChanged, this, &AgentPanel::showPending);
    form->hide();
    return form;
}

QHBoxLayout* AgentPanel::pendingActions(QWidget* page) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    bar->setSpacing(toolBarSpacing());
    auto* filter = addButton(tr("Filter and group"), IconId::Filter, "pendingFilter");
    auto* form = pendingFilters(page);
    page->layout()->addWidget(form);
    filter->setCheckable(true);
    connect(filter, &QToolButton::toggled, form, &QWidget::setVisible);
    later_ = addButton(tr("View later"), IconId::Clock, "pendingLater");
    restore_ = addButton(tr("Restore deferred turns"), IconId::Undo, "pendingRestore");
    link_ = addButton(tr("Link a handoff"), IconId::Pin, "pendingLink");
    openReview_ = addButton(tr("Review handoff"), IconId::Eye, "pendingReview");
    openTests_ = addButton(tr("Handoff tests"), IconId::Tests, "pendingTests");
    for (auto* button : {filter, later_, restore_, link_, openReview_, openTests_}) {
        bar->addWidget(button);
    }
    bar->addStretch(1);
    hidden_ = new QLabel(page);
    hidden_->setObjectName(QStringLiteral("pendingHidden"));
    hidden_->setWordWrap(true);
    hidden_->setContentsMargins(toolBarMargins());
    hidden_->hide();
    connect(later_, &QToolButton::clicked, this, [this] {
        const auto agent = selectedTurn();
        if (agent.phase == Phase::Done) {
            deferred_.insert(agent.turn());
            showPending();
        }
    });
    connect(buttonMenu(restore_), &QMenu::aboutToShow, this, &AgentPanel::restoreMenu);
    connect(buttonMenu(link_), &QMenu::aboutToShow, this, &AgentPanel::linkMenu);
    for (auto* button : {openReview_, openTests_}) {
        connect(button, &QToolButton::clicked, this, [this, button] {
            const auto agent = selectedTurn();
            useHandoff(agent, links_.value(agent.turn()), false, button == openTests_);
        });
    }
    return bar;
}

void AgentPanel::resolveWorktrees(const QList<AgentSession>& queue) {
    QStringList folders;
    for (const auto& agent : queue) {
        if (!agent.folder.isEmpty() && !worktrees_.contains(agent.folder)) {
            folders.append(agent.folder);
            worktrees_.insert(agent.folder, agent.folder);
        }
    }
    if (folders.isEmpty()) {
        return;
    }
    using Roots = QHash<QString, QString>;
    auto* job = new QFutureWatcher<Roots>(this);
    connect(job, &QFutureWatcherBase::finished, this, [this, job, generation = pendingGeneration_] {
        job->deleteLater();
        if (generation == pendingGeneration_) {
            auto* box = filters_[Worktree];
            const auto roots = job->result();
            for (auto it = roots.cbegin(); it != roots.cend(); ++it) {
                if (box->currentData().toString() == QDir::toNativeSeparators(it.key())) {
                    box->setItemData(box->currentIndex(), QDir::toNativeSeparators(it.value()));
                }
            }
            worktrees_.insert(roots);
            showPending();
        }
    });
    job->setFuture(QtConcurrent::run([folders] {
        Roots roots;
        for (const QString& path : folders) {
            QDir dir(path);
            do {
                if (dir.exists(QStringLiteral(".git"))) {
                    roots.insert(path, dir.absolutePath());
                    break;
                }
            } while (dir.cdUp());
        }
        return roots;
    }));
}

QString AgentPanel::pendingGroup(const AgentSession& agent, int index) const {
    switch (index) {
    case Project:
        return monitor_->agents().contains(agent) ? tr("This project") : tr("Other projects");
    case Worktree:
        return QDir::toNativeSeparators(worktrees_.value(agent.folder, agent.folder));
    case Agent:
        return agent.agent;
    default:
        return agent.phase == Phase::Waiting ? tr("Waiting for approval") : tr("Done");
    }
}

void AgentPanel::showPending() {
    if (!isVisible() || pages_->currentWidget() != pending_->parentWidget()) {
        return;
    }
    auto queue = monitor_->needYou();
    resolveWorktrees(queue);
    QSet<QString> live;
    QStringList folders;
    QStringList names;
    for (const auto& agent : std::as_const(queue)) {
        live.insert(agent.turn());
        folders.append(pendingGroup(agent, Worktree));
        names.append(agent.agent);
        if (agent.phase != Phase::Done) {
            deferred_.remove(agent.turn());
        }
        if (links_.contains(agent.turn()) && linkedStatus(agent).isEmpty()) {
            links_.remove(agent.turn());
        }
    }
    deferred_.intersect(live);
    links_.removeIf([&live](QHash<QString, int>::iterator it) { return !live.contains(it.key()); });
    refill(filters_[Worktree], folders);
    refill(filters_[Agent], names);
    const bool empty = queue.isEmpty();
    int hidden = 0;
    queue.removeIf([this, &hidden](const AgentSession& agent) {
        for (int field = Project; field <= Reason; ++field) {
            auto* box = filters_.at(field);
            if (box->currentIndex() > 0 && box->currentData().toString() != pendingGroup(agent, field)) {
                hidden += agent.phase == Phase::Waiting ? 1 : 0;
                return true;
            }
        }
        return deferred_.contains(agent.turn());
    });
    const int group = grouping_->currentIndex() - 1;
    if (group >= 0) {
        std::stable_sort(queue.begin(), queue.end(), [this, group](const auto& a, const auto& b) {
            return pendingGroup(a, group) < pendingGroup(b, group);
        });
    }
    hidden_->setText(tr("Approvals hidden by filters: %1").arg(hidden));
    hidden_->setVisible(hidden > 0);
    nothingPending_->setText(empty ? tr("No agent in the editor's terminals needs you") : tr("No turns match. Check filters and deferred turns."));
    renderPending(queue);
    updatePendingActions();
}

AgentSession AgentPanel::selectedTurn() const {
    if (const auto* item = pending_->currentItem()) {
        const QString turn = item->data(Qt::UserRole).toString();
        const auto queue = monitor_->needYou();
        for (const auto& agent : queue) {
            if (agent.turn() == turn) {
                return agent;
            }
        }
    }
    return {};
}

void AgentPanel::setHandoffLookup(std::function<Handoffs(const QString&)> lookup) {
    lookup_ = std::move(lookup);
    refreshHandoffs();
}

QWidget* AgentPanel::createCollaboration(QWidget* parent) {
    auto* section = new QWidget(parent);
    auto* layout = new QVBoxLayout(section);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* line = new QHBoxLayout;
    auto* label = new QLabel(tr("This window"));
    issueOrder_ = new QComboBox;
    issueOrder_->setObjectName("collaborationOrder");
    issueOrder_->addItems({tr("Most blocked parts"), tr("Handoff order")});
    issueOrder_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    line->addWidget(label);
    line->addWidget(issueOrder_, 1);
    layout->addLayout(line);
    issues_ = new QTreeWidget;
    issues_->setObjectName("collaborationIssues");
    issues_->setAccessibleName(tr("Collaboration in this window"));
    issues_->setHeaderHidden(true);
    issues_->setUniformRowHeights(true);
    issues_->setExpandsOnDoubleClick(false);
    layout->addWidget(issues_);
    connect(issueOrder_, &QComboBox::currentIndexChanged, this, &AgentPanel::showCollaboration);
    connect(issues_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const auto key = item->data(0, Qt::UserRole).toString();
        if (key.isEmpty()) {
            item->setExpanded(!item->isExpanded());
        } else if (openIssue_) {
            openIssue_(key);
        }
    });
    section->hide();
    return section;
}

void AgentPanel::setCollaboration(std::function<QList<CollaborationIssue>()> issues, std::function<void(const QString&)> open) {
    issueList_ = std::move(issues);
    openIssue_ = std::move(open);
    if (!issueList_) {
        issues_->clear();
        collaboration_->hide();
        return;
    }
    showCollaboration();
}

void AgentPanel::showCollaboration() {
    if (!issueList_ || !isVisible() || pages_->currentWidget() != pending_->parentWidget()) {
        return;
    }
    auto rows = issueList_();
    const bool byCount = issueOrder_->currentIndex() == 0;
    std::stable_sort(rows.begin(), rows.end(), [byCount](const auto& left, const auto& right) {
        if (byCount && left.affected.size() != right.affected.size()) {
            return left.affected.size() > right.affected.size();
        }
        return left.order < right.order;
    });
    QSet<QString> expanded;
    for (int i = 0; i < issues_->topLevelItemCount(); ++i) {
        auto* group = issues_->topLevelItem(i);
        for (int j = 0; j < group->childCount(); ++j) {
            if (group->child(j)->isExpanded()) {
                expanded.insert(group->child(j)->data(0, Qt::UserRole).toString());
            }
        }
    }
    const auto selected = issues_->currentItem() ? issues_->currentItem()->data(0, Qt::UserRole).toString() : QString();
    issues_->clear();
    collaboration_->setVisible(!rows.isEmpty());
    const QStringList labels{tr("Needs matching"), tr("Confirm scope"), tr("Waiting for reply"),
                             tr("Recheck"), tr("Independent work")};
    for (int i = 0; i < labels.size(); ++i) {
        QTreeWidgetItem* group = nullptr;
        for (const auto& row : std::as_const(rows)) {
            if (static_cast<int>(row.kind) != i) {
                continue;
            }
            if (!group) {
                group = new QTreeWidgetItem(issues_, {labels.at(i)});
                group->setExpanded(true);
            }
            auto* item = new QTreeWidgetItem(group, {row.title.simplified()});
            item->setData(0, Qt::UserRole, row.key);
            item->setToolTip(0, Qt::convertFromPlainText(row.title));
            for (const auto [index, detail] : row.affected.asKeyValueRange()) {
                auto* child = new QTreeWidgetItem(item, {detail.simplified()});
                child->setToolTip(0, Qt::convertFromPlainText(detail));
                const auto target = row.targets.value(index, row.key);
                child->setData(0, Qt::UserRole, target);
                if (selected == target && target != row.key) issues_->setCurrentItem(child);
            }
            item->setExpanded(expanded.contains(row.key));
            if (selected == row.key) {
                issues_->setCurrentItem(item);
            }
        }
    }
}

void AgentPanel::refreshHandoffs() {
    showPending();
    showCollaboration();
}

void AgentPanel::setTeamSummary(const QString& text) {
    teamButton_->setVisible(!text.isEmpty());
    const auto summary = teamButton_->fontMetrics().elidedText(text.section(u'\n', 0, 0), Qt::ElideRight, 160);
    teamButton_->setText(tr("Work plan…") + QStringLiteral("  ") + summary);
    teamButton_->setToolTip(Qt::convertFromPlainText(text));
    teamButton_->setAccessibleDescription(text);
}

void AgentPanel::resetPending() {
    setTeamSummary({});
    collaboration_->hide();
    issues_->clear();
    ++pendingGeneration_;
    links_.clear();
    deferred_.clear();
    worktrees_.clear();
    pending_->clear();
    for (auto* box : std::as_const(filters_)) {
        const QSignalBlocker quiet(box);
        box->setCurrentIndex(0);
    }
    grouping_->setCurrentIndex(0);
    showPending();
}

AgentPanel::Handoffs AgentPanel::candidates(const AgentSession& agent) const {
    if (lookup_ && !agent.terminal.isEmpty() && monitor_->projectTurn(agent.terminal, agent.turn()) == agent && watch_->isHere(agent)) {
        return lookup_(agent.terminal);
    }
    return {};
}

QString AgentPanel::linkedStatus(const AgentSession& agent) const {
    const int number = links_.value(agent.turn());
    if (number > 0) {
        const auto records = candidates(agent);
        for (const auto& record : records) {
            if (record.first == number) {
                return record.second;
            }
        }
    }
    return {};
}

void AgentPanel::updatePendingActions() {
    const auto agent = selectedTurn();
    later_->setEnabled(agent.phase == Phase::Done);
    restore_->setEnabled(!deferred_.isEmpty());
    link_->setEnabled(!candidates(agent).isEmpty());
    const QString status = linkedStatus(agent);
    for (auto* button : {openReview_, openTests_}) {
        button->setEnabled(!status.isEmpty());
        button->setToolTip(Qt::convertFromPlainText(button->text() + u'\n' + status));
    }
}

void AgentPanel::pendingMenu(const QPoint& point) {
    auto* item = pending_->itemAt(point);
    if (!item) {
        return;
    }
    pending_->setCurrentItem(item);
    const auto agent = selectedTurn();
    QMenu menu(this);
    for (auto* button : {later_, openReview_, openTests_}) {
        auto* action = menu.addAction(button->icon(), button->text(), this, [this, agent, button] {
            if (selectedTurn() == agent) {
                button->click();
            }
        });
        action->setEnabled(button->isEnabled());
    }
    if (link_->isEnabled()) {
        link_->menu()->setTitle(link_->text());
        menu.addMenu(link_->menu());
    }
    menu.exec(pending_->viewport()->mapToGlobal(point));
}

void AgentPanel::restoreMenu() {
    auto* menu = restore_->menu();
    menu->clear();
    const auto queue = monitor_->needYou();
    for (const auto& agent : queue) {
        if (deferred_.contains(agent.turn())) {
            const QString label = pendingText(agent).simplified().replace(u'&', QStringLiteral("&&"));
            menu->addAction(label, this, [this, turn = agent.turn()] {
                deferred_.remove(turn);
                showPending();
            });
        }
    }
}

void AgentPanel::linkMenu() {
    auto* menu = link_->menu();
    menu->clear();
    const auto agent = selectedTurn();
    const auto records = candidates(agent);
    for (const auto& [number, status] : records) {
        const QString label = tr("Link %1 to this turn in %2").arg(status.simplified(), agent.terminal);
        menu->addAction(QString(label).replace(u'&', QStringLiteral("&&")), this, [this, agent, number, generation = pendingGeneration_] {
            if (generation == pendingGeneration_) {
                useHandoff(agent, number, true, false);
            }
        });
    }
    if (links_.contains(agent.turn())) {
        menu->addAction(tr("Unlink handoff"), this, [this, turn = agent.turn(), generation = pendingGeneration_] {
            if (generation == pendingGeneration_) {
                links_.remove(turn);
                showPending();
            }
        });
    }
}

void AgentPanel::useHandoff(const AgentSession& expected, int number, bool link, bool tests) {
    if (number <= 0 || expected.terminal.isEmpty()) {
        return;
    }
    // 選單打開後代理可能已換回合，重新讀取才連結或跳轉。
    // A new turn may have begun while the menu was open. Read again before linking or navigating.
    monitor_->refreshThen([panel = QPointer<AgentPanel>(this), generation = pendingGeneration_, expected, number, link, tests] {
        if (!panel || panel->pendingGeneration_ != generation || panel->selectedTurn() != expected) {
            return;
        }
        const auto records = panel->candidates(expected);
        if (std::none_of(records.cbegin(), records.cend(), [number](const auto& record) { return record.first == number; })) {
            panel->showPending();
            return;
        }
        if (link) {
            panel->links_.insert(expected.turn(), number);
            panel->showPending();
        } else if (panel->links_.value(expected.turn()) == number) {
            emit panel->handoffActivated(expected, number, tests);
        }
    });
}

}  // namespace je
