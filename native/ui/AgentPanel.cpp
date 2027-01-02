#include "ui/AgentPanel.h"

#include "core/AgentLimitWatch.h"
#include "ui/AgentConversationsView.h"
#include "ui/AgentLimitsView.h"
#include "ui/AgentMonitor.h"
#include "ui/AgentUsageView.h"
#include "ui/AgentWatch.h"
#include "ui/IconButton.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSplitter>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kAgentsShare = 1;
constexpr int kUsageShare = 1;
constexpr int kAgentsHeight = 280;
constexpr int kTwoColumnWidth = 640;
constexpr int kIdRole = Qt::UserRole;

// 分隔器只讀取最小尺寸，須把摘要與價格說明在目前欄寬的換行高度算進去。
// The splitter uses the minimum size. Include wrapped totals and price notes at the current width.
class UsageColumn final : public QWidget {
public:
    QSize minimumSizeHint() const override {
        auto size = QWidget::minimumSizeHint();
        size.setHeight(qMax(size.height(), layout()->minimumHeightForWidth(width())));
        return size;
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        if (event->oldSize().width() != width()) {
            updateGeometry();
        }
    }
};

// 側邊停駐時上下排列。下方停駐時讓代理和用量並排，空間再小也能捲到每個控制項。
// Stack the sections in a sidebar. In a shallow dock, put usage beside the agents and keep every control reachable.
class AgentSections final : public QScrollArea {
public:
    AgentSections(AgentLimitsView* limits, QTabWidget* pages, AgentUsageView* usage, QWidget* parent)
        : QScrollArea(parent), limits_(limits), parts_(new QSplitter(Qt::Vertical)) {
        setFrameShape(QFrame::NoFrame);
        setWidgetResizable(true);
        auto* body = new QWidget;
        body->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        stack_ = new QVBoxLayout(body);
        stack_->setContentsMargins(0, 0, 0, 0);
        stack_->addWidget(limits_);
        stack_->addWidget(parts_, 1);
        auto* lower = new UsageColumn;
        usage_ = new QVBoxLayout(lower);
        usage_->setContentsMargins(toolBarMargins());
        usage_->addWidget(usage, 1);
        parts_->setChildrenCollapsible(false);
        parts_->addWidget(pages);
        parts_->addWidget(lower);
        parts_->setStretchFactor(0, kAgentsShare);
        parts_->setStretchFactor(1, kUsageShare);
        // 沒有指定大小時，用量的清單會把代理擠到只剩一列 / Without sizes the usage list leaves agents a single row.
        parts_->setSizes({scaled(kAgentsHeight), scaled(kAgentsHeight) * kUsageShare / kAgentsShare});
        setWidget(body);
        body->setAutoFillBackground(false);
        viewport()->setAutoFillBackground(false);
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        const bool columns = width() >= scaled(kTwoColumnWidth) && height() < scaled(2 * kAgentsHeight);
        const auto direction = columns ? Qt::Horizontal : Qt::Vertical;
        if (parts_->orientation() != direction) {
            parts_->setOrientation(direction);
            // 額度跟用量排在同一欄，讓代理清單用滿高度。無額度時保持隱藏。
            // Give the list the full height by grouping limits with usage. Keep empty limits hidden.
            const bool hidden = limits_->isHidden();
            (columns ? stack_ : usage_)->removeWidget(limits_);
            (columns ? usage_ : stack_)->insertWidget(0, limits_);
            limits_->setVisible(!hidden);
        }
        QScrollArea::resizeEvent(event);
    }

private:
    AgentLimitsView* limits_;
    QSplitter* parts_;
    QVBoxLayout* stack_;
    QVBoxLayout* usage_;
};

bool isWorking(const ListedAgent& agent) {
    return agent.knowsPhase && agent.session.phase == AgentSession::Phase::Working;
}

/// 做完了，之後也接得回來 / It is done, and its conversation can go on later.
bool mayRest(const ListedAgent& agent) {
    return agent.knowsPhase && agent.session.phase == AgentSession::Phase::Done && !agent.conversation.isEmpty() && !resumeCommand(agent.session.agent, agent.conversation).isEmpty();
}

QString memoryText(qint64 bytes) {
    constexpr qint64 kGibibyte = 1024LL * 1024 * 1024;
    return QLocale().formattedDataSize(bytes, bytes < kGibibyte ? 0 : 1);
}

}  // namespace

AgentPanel::AgentPanel(AgentMonitor* monitor, AgentWatch* watch, AgentLimitWatch* limits, const QString& configFolder, QWidget* parent)
    : QWidget(parent), monitor_(monitor), watch_(watch), limits_(limits), pages_(new QTabWidget(this)),
      total_(new QLabel(this)), list_(new QListWidget(this)),
      empty_(new QLabel(tr("No agent is running on this computer. Start one here, or run it in any terminal."), this)), message_(new QLineEdit(this)),
      send_(new QToolButton(this)), usage_(new AgentUsageView(configFolder, this)),
      conversations_(new AgentConversationsView(watch, usage_, this)) {
    pages_->setObjectName(QStringLiteral("agentPages"));
    pages_->setDocumentMode(true);
    pages_->addTab(createAgents(), tr("Running"));
    pages_->addTab(conversations_, tr("Conversations"));
    pages_->addTab(createPending(), tr("Needs You"));
    auto* refresh = addButton(tr("Refresh agent usage and limits"), IconId::Refresh, "agentUsageRefresh");
    pages_->setCornerWidget(refresh);
    connect(refresh, &QToolButton::clicked, usage_, &AgentUsageView::manualRefreshRequested);
    connect(usage_, &AgentUsageView::manualRefreshRequested, limits_, &AgentLimitWatch::manualRefresh);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* left = new AgentLimitsView(limits, this);
    layout->addWidget(new AgentSections(left, pages_, usage_, this));
    connectAgents();
    connect(left, &AgentLimitsView::claudeLimitsRequested, this, &AgentPanel::claudeLimitsRequested);
    connect(usage_, &AgentUsageView::updated, this, &AgentPanel::showAgents);
    connect(watch_, &AgentWatch::scanned, this, &AgentPanel::take);
    connect(watch_, &AgentWatch::restingChanged, this, &AgentPanel::take);
    connect(conversations_, &AgentConversationsView::resumeRequested, this, &AgentPanel::resumeRequested);
    connect(conversations_, &AgentConversationsView::showRequested, this, &AgentPanel::showRequested);
    showAgents();
}

void AgentPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    watch_->setWatched(true);
    refreshHandoffs();
    limits_->refresh();
}

void AgentPanel::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    watch_->setWatched(false);
}

void AgentPanel::take() {
    if (!isVisible()) {
        return;
    }
    const QList<ListedAgent> before = std::exchange(agents_, watch_->agents());
    resting_ = watch_->resting();
    // 剛結束的還沒掃描到時，不要同時列在兩邊 / One that just ended is not listed twice before a scan notices.
    agents_.removeIf([this](const ListedAgent& agent) {
        return std::any_of(resting_.cbegin(), resting_.cend(), [&agent](const PastConversation& each) { return each.agent == agent.session.agent && each.conversation == agent.conversation; });
    });
    QSet<QString> conversations;
    for (const PastConversation& each : std::as_const(resting_)) {
        conversations.insert(each.conversation);
    }
    bool finished = false;
    for (const ListedAgent& agent : std::as_const(agents_)) {
        if (!agent.conversation.isEmpty()) {
            conversations.insert(agent.conversation);
        }
        finished = finished || (!isWorking(agent) && std::any_of(before.cbegin(), before.cend(), [&agent](const ListedAgent& each) {
            return each.session.id == agent.session.id && isWorking(each);
        }));
    }
    showAgents();
    usage_->setConversations(conversations);
    // 一輪結束時用量才寫進紀錄 / The usage is in the log once a turn has ended.
    if (finished) {
        usage_->refresh();
    }
}

QWidget* AgentPanel::createAgents() {
    auto* start = addButton(tr("Start Agent…"), IconId::Plus, "agentStart");
    auto* worktrees = addButton(tr("Worktrees…"), IconId::Branch, "agentWorktrees");
    show_ = addButton(tr("Go to Its Terminal"), IconId::Terminal, "agentShow");
    interrupt_ = addButton(tr("Interrupt"), IconId::Stop, "agentInterrupt");
    rest_ = addButton(tr("Let It Rest"), IconId::Pause, "agentRest");
    review_ = addButton(tr("Review Changes"), IconId::Eye, "agentReview");
    auto* draft = addButton(tr("Handoff Draft…"), IconId::Edit, "agentHandoff");
    auto* workflows = addButton(tr("Workflows"), IconId::Diagram, "agentWorkflows");
    connect(workflows, &QToolButton::clicked, this, &AgentPanel::workflowRequested);
    connect(draft, &QToolButton::clicked, this, &AgentPanel::handoffRequested);
    auto* more = new QMenu(draft);
    more->addAction(tr("Work plan…"), this, &AgentPanel::teamRequested);
    more->addAction(tr("Transfer handoffs…"), this, &AgentPanel::transferRequested);
    draft->setMenu(more);
    draft->setPopupMode(QToolButton::MenuButtonPopup);
    auto* recent = addButton(tr("Recent Handoffs"), IconId::Clock, "agentRecent");
    auto* menu = new QMenu(recent);
    recent->setMenu(menu);
    recent->setPopupMode(QToolButton::InstantPopup);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        menu->clear();
        const auto* agent = current();
        emit recentRequested(menu, agent ? agent->terminal : QString());
    });
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    bar->setSpacing(toolBarSpacing());
    for (QToolButton* button : {start, worktrees, show_, interrupt_, rest_, review_, draft, workflows, recent}) {
        bar->addWidget(button);
    }
    bar->addStretch(1);
    list_->setObjectName(QStringLiteral("agentList"));
    list_->setTextElideMode(Qt::ElideRight);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    forget_ = new QAction(tr("Remove from This List"), list_);
    forget_->setObjectName(QStringLiteral("agentForget"));
    forget_->setShortcut(QKeySequence::Delete);
    forget_->setShortcutContext(Qt::WidgetShortcut);
    list_->addAction(forget_);
    list_->setContextMenuPolicy(Qt::ActionsContextMenu);
    total_->setObjectName(QStringLiteral("agentTotal"));
    total_->setWordWrap(true);
    total_->setContentsMargins(toolBarMargins());
    empty_->setWordWrap(true);
    empty_->setAlignment(Qt::AlignTop);
    empty_->setContentsMargins(toolBarMargins());
    message_->setObjectName(QStringLiteral("agentMessage"));
    send_->setObjectName(QStringLiteral("agentSend"));
    send_->setText(tr("Send"));
    showIconOnly(send_, IconId::ArrowRight);
    auto* line = new QHBoxLayout;
    line->setContentsMargins(toolBarMargins());
    line->addWidget(message_, 1);
    line->addWidget(send_);
    auto* agents = new QWidget(this);
    auto* upper = new QVBoxLayout(agents);
    upper->setContentsMargins(0, 0, 0, 0);
    upper->setSpacing(0);
    upper->addLayout(bar);
    upper->addWidget(total_);
    upper->addWidget(empty_, 1);
    upper->addWidget(list_, 1);
    upper->addLayout(line);
    connect(start, &QToolButton::clicked, this, &AgentPanel::startRequested);
    connect(worktrees, &QToolButton::clicked, this, &AgentPanel::worktreesRequested);
    return agents;
}

QString AgentPanel::pendingText(const AgentSession& agent) const {
    QStringList details{agentFolderLabel(agent.folder), timeAgo(agent.since)};
    QString summary = agent.message;
    if (summary.isEmpty()) {
        for (const ListedAgent& row : watch_->agents()) {
            if (row.session.turn() == agent.turn()) {
                summary = row.answer.isEmpty() ? row.title : row.answer;
                break;
            }
        }
    }
    if (!summary.isEmpty()) {
        details.append(summary.simplified());
    }
    return agentText(agent) + u'\n' + details.join(QStringLiteral(" · "));
}

void AgentPanel::renderPending(const QList<AgentSession>& queue) {
    const QListWidgetItem* selected = pending_->currentItem();
    const QString turn = selected != nullptr ? selected->data(kIdRole).toString() : QString();
    bool reordered = queue.size() != pending_->count();
    for (int i = 0; !reordered && i < pending_->count(); ++i) {
        reordered = pending_->item(i)->data(kIdRole).toString() != queue.at(i).turn();
    }
    // 滑鼠按住時若換了回合，放開時不能跳到新回合 / A different turn must not inherit a mouse press in progress.
    if (reordered) {
        pending_->clear();
    }
    int row = 0;
    for (const AgentSession& agent : queue) {
        auto* item = reordered ? new QListWidgetItem(pending_) : pending_->item(row);
        item->setData(kIdRole, agent.turn());
        QString text = pendingText(agent);
        if (grouping_->currentIndex() > 0) {
            text.prepend(pendingGroup(agent, grouping_->currentIndex() - 1) + u'\n');
        }
        const QString status = linkedStatus(agent);
        if (!status.isEmpty()) {
            text += u'\n' + status;
        }
        item->setText(text);
        item->setToolTip(Qt::convertFromPlainText(QDir::toNativeSeparators(agent.folder) + u'\n' + item->text() + u'\n'
                                                 + tr("Select a turn with the arrow keys or right-click it to see actions.")));
        if (reordered) {
            item->setIcon(agentIcon(agent.phase));
            if (turn == agent.turn()) {
                pending_->setCurrentItem(item);
            }
        }
        ++row;
    }
    nothingPending_->setVisible(queue.isEmpty());
    pending_->setVisible(!queue.isEmpty());
}

void AgentPanel::connectAgents() {
    const auto act = [this](QToolButton* button, void (AgentPanel::*request)(const AgentSession&)) {
        connect(button, &QToolButton::clicked, this, [this, request] {
            if (const AgentSession* agent = current()) {
                // 收到的人可能讓清單重排，先複製 / Whoever receives it may reorder the list, so it gets a copy.
                emit (this->*request)(AgentSession(*agent));
            }
        });
    };
    connect(show_, &QToolButton::clicked, this, &AgentPanel::go);
    connect(rest_, &QToolButton::clicked, this, [this] {
        if (const ListedAgent* agent = currentAgent()) {
            emit restRequested(ListedAgent(*agent));
        }
    });
    connect(forget_, &QAction::triggered, this, [this] {
        if (const PastConversation* resting = currentResting()) {
            watch_->removeResting(PastConversation(*resting));
        }
    });
    act(interrupt_, &AgentPanel::interruptRequested);
    act(review_, &AgentPanel::reviewRequested);
    connect(list_, &QListWidget::itemActivated, show_, &QToolButton::click);
    connect(list_, &QListWidget::currentRowChanged, this, &AgentPanel::updateButtons);
    connect(message_, &QLineEdit::textChanged, this, &AgentPanel::updateButtons);
    connect(message_, &QLineEdit::returnPressed, this, &AgentPanel::send);
    connect(send_, &QToolButton::clicked, this, &AgentPanel::send);
}

QToolButton* AgentPanel::addButton(const QString& text, IconId icon, const char* name) {
    auto* button = new QToolButton(this);
    button->setText(text);
    button->setObjectName(QLatin1StringView(name));
    return showIconOnly(button, icon);
}

void AgentPanel::setProject(const QString& root) {
    if (project_ != root) {
        project_ = root;
        resetPending();
    }
    usage_->setProject(root);
    conversations_->setProject(root);
}

void AgentPanel::go() {
    if (const PastConversation* resting = currentResting()) {
        emit resumeRequested(PastConversation(*resting));
    } else if (const AgentSession* agent = current()) {
        emit showRequested(AgentSession(*agent));
    }
}

const ListedAgent* AgentPanel::currentAgent() const {
    const int row = list_->currentRow();
    return row >= 0 && row < agents_.size() ? &agents_.at(row) : nullptr;
}

const AgentSession* AgentPanel::current() const {
    const ListedAgent* agent = currentAgent();
    return agent != nullptr ? &agent->session : nullptr;
}

const PastConversation* AgentPanel::currentResting() const {
    const qsizetype row = list_->currentRow() - agents_.size();
    return row >= 0 && row < resting_.size() ? &resting_.at(row) : nullptr;
}

void AgentPanel::showAgents() {
    const QListWidgetItem* before = list_->currentItem();
    const QString selected = before != nullptr ? before->data(kIdRole).toString() : QString();
    const QSignalBlocker quiet(list_);
    const int count = static_cast<int>(agents_.size() + resting_.size());
    while (list_->count() > count) {
        delete list_->takeItem(list_->count() - 1);
    }
    int current = 0;
    for (int row = 0; row < count; ++row) {
        if (row == list_->count()) {
            list_->addItem(new QListWidgetItem);
        }
        if (row < agents_.size()) {
            showRow(row, agents_.at(row));
        } else {
            showResting(row, resting_.at(row - agents_.size()));
        }
        // 去休息或接回之後，選的還是同一段對話 / The same conversation stays selected when it goes to rest or goes on.
        current = list_->item(row)->data(kIdRole).toString() == selected ? row : current;
    }
    list_->setCurrentRow(count == 0 ? -1 : current);
    list_->setVisible(count > 0);
    // 還沒找過就不說沒有 / It does not say that there is none before it has looked.
    empty_->setVisible(count == 0);
    empty_->setEnabled(watch_->hasLooked());
    showTotal();
    updateButtons();
}

void AgentPanel::showRow(int row, const ListedAgent& agent) {
    const AgentSession& session = agent.session;
    const UsageTotal used = usage_->conversation(agent.conversation);
    QStringList parts{tr("%1, %2").arg(agentFolderLabel(session.folder), timeAgo(session.since))};
    QStringList tip{QDir::toNativeSeparators(session.folder)};
    if (!agent.distribution.isEmpty()) {
        parts.append(tr("WSL: %1").arg(agent.distribution));
        tip.append(tr("It runs in WSL, so its cost and memory are not shown."));
    }
    if (!used.isEmpty()) {
        parts.append(costText(used));
    }
    if (agent.memory > 0) {
        parts.append(memoryText(agent.memory));
        tip.append(tr("%1 of memory, with the programs it started").arg(memoryText(agent.memory)));
    }
    // 停下來之後，它說了什麼比標題有用 / Once it stopped, what it said is worth more than the title.
    const QString about = !session.message.isEmpty() ? session.message : !agent.answer.isEmpty() ? agent.answer : agent.title;
    if (!about.isEmpty()) {
        parts.append(about);
    }
    for (const QString& line : {agent.title, session.message, agent.answer}) {
        if (!line.isEmpty()) {
            tip.append(line);
        }
    }
    if (!used.isEmpty()) {
        tip.append(tr("This conversation so far: %1").arg(usageSummary(used)));
        tip.append(usageDetails(used));
    } else if (agent.distribution.isEmpty() && !recordsItsUse(session.agent)) {
        tip.append(tr("%1 keeps no record on this computer of what it uses.").arg(session.agent));
    }
    QListWidgetItem* item = list_->item(row);
    // 看過的不再像新的那樣顯眼 / One that was looked at no longer stands out like a new one.
    item->setIcon(!agent.knowsPhase ? icon(IconId::Agent, IconTone::Accent) : watch_->isSeen(session) ? icon(IconId::Success, IconTone::Muted) : agentIcon(session.phase));
    item->setText((agent.knowsPhase ? agentText(session) : tr("%1 is running").arg(session.agent)) + u'\n' + parts.join(QStringLiteral(" · ")));
    item->setData(kIdRole, session.id);
    item->setToolTip(Qt::convertFromPlainText(tip.join(u'\n')));
}

void AgentPanel::showResting(int row, const PastConversation& conversation) {
    const UsageTotal used = usage_->conversation(conversation.conversation);
    QStringList parts{tr("%1, %2").arg(agentFolderLabel(conversation.folder), timeAgo(QDateTime::fromMSecsSinceEpoch(conversation.modified)))};
    if (!used.isEmpty()) {
        parts.append(costText(used));
    }
    if (!conversation.title.isEmpty()) {
        parts.append(conversation.title);
    }
    QListWidgetItem* item = list_->item(row);
    item->setIcon(icon(IconId::Pause, IconTone::Muted));
    item->setText(tr("%1 is resting").arg(conversation.agent) + u'\n' + parts.join(QStringLiteral(" · ")));
    item->setData(kIdRole, conversation.conversation);
    item->setToolTip(Qt::convertFromPlainText(QDir::toNativeSeparators(conversation.folder) + u'\n' + tr("It uses no memory. Press Enter to continue its conversation.")));
}

void AgentPanel::showTotal() {
    UsageTotal all;
    qint64 memory = 0;
    QSet<QString> counted;
    for (const ListedAgent& agent : std::as_const(agents_)) {
        memory += agent.memory;
        // 同一段對話可能開了兩次 / The same conversation may be open twice.
        if (!agent.conversation.isEmpty() && !counted.contains(agent.conversation)) {
            counted.insert(agent.conversation);
            all += usage_->conversation(agent.conversation);
        }
    }
    total_->setVisible(!agents_.isEmpty());
    const QString text = all.isEmpty() ? tr("Agents: %1").arg(agents_.size())
                                       : tr("Agents: %1, together %2").arg(agents_.size()).arg(usageSummary(all));
    total_->setText(memory > 0 ? tr("%1, %2 of memory").arg(text, memoryText(memory)) : text);
    total_->setToolTip(all.isEmpty() ? QString() : tr("Their whole conversations, also from earlier days.") + u'\n' + usageDetails(all));
}

void AgentPanel::showRest(const ListedAgent* agent, bool here) {
    rest_->setEnabled(here && agent != nullptr && mayRest(*agent));
    QString why = tr("Ends an agent that is done, to free its memory. It stays in this list, and its conversation can go on later.");
    if (agent != nullptr && here && !rest_->isEnabled()) {
        why = agent->knowsPhase && agent->session.phase != AgentSession::Phase::Done ? tr("It is not done yet.") : tr("Its conversation could not be continued later.");
    }
    rest_->setToolTip(rest_->text() + u'\n' + why);
}

void AgentPanel::updateButtons() {
    using Phase = AgentSession::Phase;
    const AgentSession* agent = current();
    const bool here = agent != nullptr && watch_->isHere(*agent);
    // 正在等核准時，送出的文字會被當成回答 / While it waits for approval, whatever is sent would be taken for the answer.
    const bool asking = here && agent->phase == Phase::Waiting && agent->reportsItself();
    const PastConversation* resting = currentResting();
    show_->setEnabled(here || resting != nullptr);
    show_->setIcon(icon(resting != nullptr ? IconId::Resume : IconId::Terminal));
    show_->setText(resting != nullptr ? tr("Continue Here") : tr("Go to Its Terminal"));
    show_->setAccessibleName(show_->text());
    show_->setToolTip(show_->text());
    forget_->setEnabled(resting != nullptr);
    showRest(currentAgent(), here);
    interrupt_->setEnabled(here && agent->phase != Phase::Done);
    review_->setEnabled(agent != nullptr);
    message_->setEnabled(here && !asking);
    send_->setEnabled(message_->isEnabled() && !message_->text().trimmed().isEmpty());
    message_->setPlaceholderText(resting != nullptr ? tr("Continue its conversation first")
                                 : agent == nullptr ? QString()
                                 : !here          ? tr("It runs outside this window's terminals")
                                 : asking         ? tr("Answer it in its terminal first")
                                                  : tr("Tell %1 what to do").arg(agent->agent));
}

void AgentPanel::send() {
    const AgentSession* agent = current();
    if (agent == nullptr || !send_->isEnabled()) {
        return;
    }
    emit sendRequested(AgentSession(*agent), message_->text().trimmed());
    message_->clear();
}

}  // namespace je
