#include "ui/AgentPanel.h"

#include "ui/AgentMonitor.h"
#include "ui/AgentUsageView.h"
#include "ui/IconButton.h"
#include "ui/UiMetrics.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kAgentsShare = 2;
constexpr int kUsageShare = 3;
constexpr int kAgentsHeight = 280;
constexpr int kIdRole = Qt::UserRole;

}  // namespace

AgentPanel::AgentPanel(AgentMonitor* monitor, IsHere isHere, const QString& configFolder, QWidget* parent)
    : QWidget(parent), monitor_(monitor), isHere_(std::move(isHere)), list_(new QListWidget(this)),
      empty_(new QLabel(tr("No agent is running. Start one here, or run it in the terminal."), this)), message_(new QLineEdit(this)),
      send_(new QToolButton(this)), usage_(new AgentUsageView(configFolder, this)) {
    auto* lower = new QWidget(this);
    auto* usage = new QVBoxLayout(lower);
    usage->setContentsMargins(toolBarMargins());
    usage->addWidget(usage_);
    auto* parts = new QSplitter(Qt::Vertical, this);
    parts->setChildrenCollapsible(false);
    parts->addWidget(createAgents());
    parts->addWidget(lower);
    parts->setStretchFactor(0, kAgentsShare);
    parts->setStretchFactor(1, kUsageShare);
    // 沒有指定大小時，用量的清單會把代理擠到只剩一列 / Without sizes the list of the usage leaves the agents a single row.
    parts->setSizes({scaled(kAgentsHeight), scaled(kAgentsHeight) * kUsageShare / kAgentsShare});
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(parts);
    connectAgents();
    connect(usage_, &AgentUsageView::claudeLimitsRequested, this, &AgentPanel::claudeLimitsRequested);
    connect(monitor_, &AgentMonitor::changed, this, &AgentPanel::showAgents);
    // 一輪結束時用量才寫進紀錄 / The usage is in the log once a turn has ended.
    connect(monitor_, &AgentMonitor::attention, usage_, &AgentUsageView::refresh);
    showAgents();
}

QWidget* AgentPanel::createAgents() {
    auto* start = addButton(tr("Start Agent…"), IconId::Plus, "agentStart");
    auto* worktrees = addButton(tr("Worktrees…"), IconId::Branch, "agentWorktrees");
    show_ = addButton(tr("Go to Its Terminal"), IconId::Terminal, "agentShow");
    interrupt_ = addButton(tr("Interrupt"), IconId::Stop, "agentInterrupt");
    review_ = addButton(tr("Review Changes"), IconId::Eye, "agentReview");
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    bar->setSpacing(toolBarSpacing());
    for (QToolButton* button : {start, worktrees, show_, interrupt_, review_}) {
        bar->addWidget(button);
    }
    bar->addStretch(1);
    list_->setObjectName(QStringLiteral("agentList"));
    list_->setTextElideMode(Qt::ElideRight);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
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
    upper->addWidget(empty_, 1);
    upper->addWidget(list_, 1);
    upper->addLayout(line);
    connect(start, &QToolButton::clicked, this, &AgentPanel::startRequested);
    connect(worktrees, &QToolButton::clicked, this, &AgentPanel::worktreesRequested);
    return agents;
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
    act(show_, &AgentPanel::showRequested);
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
    usage_->setProject(root);
}

const AgentSession* AgentPanel::current() const {
    const int row = list_->currentRow();
    return row >= 0 && row < agents_.size() ? &agents_.at(row) : nullptr;
}

void AgentPanel::showAgents() {
    const AgentSession* before = current();
    const QString selected = before != nullptr ? before->id : QString();
    agents_ = monitor_->agents();
    for (const AgentSession& agent : monitor_->everywhere()) {
        if (std::none_of(agents_.cbegin(), agents_.cend(), [&agent](const AgentSession& each) { return each.id == agent.id; })) {
            agents_.append(agent);
        }
    }
    const QSignalBlocker quiet(list_);
    list_->clear();
    int row = 0;
    for (const AgentSession& agent : std::as_const(agents_)) {
        const QString where = tr("%1, %2").arg(QFileInfo(agent.folder).fileName(), timeAgo(agent.since));
        auto* item = new QListWidgetItem(agentIcon(agent.phase), agentText(agent) + u'\n' + (agent.message.isEmpty() ? where : where + QStringLiteral(" · ") + agent.message), list_);
        item->setData(kIdRole, agent.id);
        item->setToolTip(Qt::convertFromPlainText(agent.folder + u'\n' + agent.message));
        row = agent.id == selected ? list_->count() - 1 : row;
    }
    list_->setCurrentRow(agents_.isEmpty() ? -1 : row);
    list_->setVisible(!agents_.isEmpty());
    empty_->setVisible(agents_.isEmpty());
    updateButtons();
}

void AgentPanel::updateButtons() {
    using Phase = AgentSession::Phase;
    const AgentSession* agent = current();
    const bool here = agent != nullptr && isHere_(*agent);
    // 正在等核准時，送出的文字會被當成回答 / While it waits for approval, whatever is sent would be taken for the answer.
    const bool asking = here && agent->phase == Phase::Waiting && agent->reportsItself();
    show_->setEnabled(here);
    interrupt_->setEnabled(here && agent->phase != Phase::Done);
    review_->setEnabled(agent != nullptr);
    message_->setEnabled(here && !asking);
    send_->setEnabled(message_->isEnabled() && !message_->text().trimmed().isEmpty());
    message_->setPlaceholderText(agent == nullptr ? QString()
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
