#include "ui/AgentPanel.h"

#include "core/AgentLimitWatch.h"
#include "core/WorkerPools.h"
#include "ui/AgentLimitsView.h"
#include "ui/AgentMonitor.h"
#include "ui/AgentUsageView.h"
#include "ui/IconButton.h"
#include "ui/UiMetrics.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProcessEnvironment>
#include <QSplitter>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kAgentsShare = 1;
constexpr int kUsageShare = 1;
constexpr int kAgentsHeight = 280;
constexpr int kIdRole = Qt::UserRole;

QThreadPool* scanPool() {
    static QThreadPool* pool = createWorkerPool(1);
    return pool;
}

bool isWorking(const ListedAgent& agent) {
    return agent.knowsPhase && agent.session.phase == AgentSession::Phase::Working;
}

}  // namespace

AgentPanel::AgentPanel(AgentMonitor* monitor, AgentLimitWatch* limits, Terminals terminals, const QString& configFolder, QWidget* parent)
    : QWidget(parent), monitor_(monitor), limits_(limits), terminals_(std::move(terminals)),
      scanner_(std::make_shared<AgentScanner>(UsageFolders::ofThisComputer())), timer_(new QTimer(this)),
      total_(new QLabel(this)), list_(new QListWidget(this)),
      empty_(new QLabel(tr("No agent is running on this computer. Start one here, or run it in any terminal."), this)), message_(new QLineEdit(this)),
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
    auto* left = new AgentLimitsView(limits, this);
    layout->addWidget(left);
    layout->addWidget(parts, 1);
    connectAgents();
    connect(left, &AgentLimitsView::claudeLimitsRequested, this, &AgentPanel::claudeLimitsRequested);
    connect(usage_, &AgentUsageView::updated, this, &AgentPanel::showAgents);
    connect(monitor_, &AgentMonitor::changed, this, &AgentPanel::scan);
    timer_->setInterval(kScanMs);
    connect(timer_, &QTimer::timeout, this, [this] {
        if (!window()->isMinimized()) {
            scan();
        }
    });
    showAgents();
}

void AgentPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    timer_->start();
    scan();
    limits_->refresh();
}

void AgentPanel::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    timer_->stop();
    again_ = false;
}

void AgentPanel::scan() {
    if (!isVisible()) {
        return;
    }
    if (scanning_) {
        again_ = true;
        return;
    }
    scanning_ = true;
    auto* watcher = new QFutureWatcher<QList<ListedAgent>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        scanning_ = false;
        take(watcher->result());
        if (std::exchange(again_, false)) {
            scan();
        }
    });
    watcher->setFuture(QtConcurrent::run(scanPool(), [scanner = scanner_, known = monitor_->everywhere(), terminals = terminals_(), root = project_] {
        return listAgents(known, scanner->scan(), terminals, root);
    }));
}

void AgentPanel::take(const QList<ListedAgent>& agents) {
    scanned_ = true;
    const QList<ListedAgent> before = std::exchange(agents_, agents);
    QSet<QString> conversations;
    bool finished = false;
    for (const ListedAgent& agent : agents) {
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
    project_ = root;
    usage_->setProject(root);
    scan();
}

const AgentSession* AgentPanel::current() const {
    const int row = list_->currentRow();
    return row >= 0 && row < agents_.size() ? &agents_.at(row).session : nullptr;
}

void AgentPanel::showAgents() {
    const QListWidgetItem* before = list_->currentItem();
    const QString selected = before != nullptr ? before->data(kIdRole).toString() : QString();
    const QSignalBlocker quiet(list_);
    while (list_->count() > agents_.size()) {
        delete list_->takeItem(list_->count() - 1);
    }
    int current = 0;
    for (int row = 0; row < agents_.size(); ++row) {
        if (row == list_->count()) {
            list_->addItem(new QListWidgetItem);
        }
        showRow(row, agents_.at(row));
        current = agents_.at(row).session.id == selected ? row : current;
    }
    list_->setCurrentRow(agents_.isEmpty() ? -1 : current);
    list_->setVisible(!agents_.isEmpty());
    // 還沒找過就不說沒有 / It does not say that there is none before it has looked.
    empty_->setVisible(agents_.isEmpty());
    empty_->setEnabled(scanned_);
    showTotal();
    updateButtons();
}

void AgentPanel::showRow(int row, const ListedAgent& agent) {
    const AgentSession& session = agent.session;
    const UsageTotal used = usage_->conversation(agent.conversation);
    const QString folder = QFileInfo(session.folder).fileName();
    QStringList parts{tr("%1, %2").arg(folder.isEmpty() ? tr("unknown") : folder, timeAgo(session.since))};
    QStringList tip{QDir::toNativeSeparators(session.folder)};
    if (!used.isEmpty()) {
        parts.append(costText(used));
    }
    if (const QString about = session.message.isEmpty() ? agent.title : session.message; !about.isEmpty()) {
        parts.append(about);
        tip.append(about);
    }
    if (!used.isEmpty()) {
        tip.append(tr("This conversation so far: %1 tokens, about %2").arg(shortCount(used.tokens()), costText(used)));
        tip.append(usageDetails(used));
    } else if (!recordsItsUse(session.agent)) {
        tip.append(tr("%1 keeps no record on this computer of what it uses.").arg(session.agent));
    }
    QListWidgetItem* item = list_->item(row);
    item->setIcon(agent.knowsPhase ? agentIcon(session.phase) : icon(IconId::Agent, IconTone::Accent));
    item->setText((agent.knowsPhase ? agentText(session) : tr("%1 is running").arg(session.agent)) + u'\n' + parts.join(QStringLiteral(" · ")));
    item->setData(kIdRole, session.id);
    item->setToolTip(Qt::convertFromPlainText(tip.join(u'\n')));
}

void AgentPanel::showTotal() {
    UsageTotal all;
    QSet<QString> counted;
    for (const ListedAgent& agent : std::as_const(agents_)) {
        // 同一段對話可能開了兩次 / The same conversation may be open twice.
        if (!agent.conversation.isEmpty() && !counted.contains(agent.conversation)) {
            counted.insert(agent.conversation);
            all += usage_->conversation(agent.conversation);
        }
    }
    total_->setVisible(!agents_.isEmpty());
    total_->setText(all.isEmpty() ? tr("Agents: %1").arg(agents_.size())
                                      : tr("Agents: %1, together %2 tokens, about %3").arg(agents_.size()).arg(shortCount(all.tokens()), costText(all)));
    total_->setToolTip(all.isEmpty() ? QString() : tr("Their whole conversations, also from earlier days.") + u'\n' + usageDetails(all));
}

void AgentPanel::updateButtons() {
    using Phase = AgentSession::Phase;
    const AgentSession* agent = current();
    const QList<QString> terminals = terminals_().values();
    const bool here = agent != nullptr && terminals.contains(agent->terminal);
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
