#include "ui/AgentUsageView.h"

#include "core/ModelPrices.h"
#include "core/WorkerPools.h"
#include "ui/IconButton.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPromise>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

// 找出有變動的檔案，兩千個約用 0.17 秒 CPU / Finding what changed costs about 0.17 s of CPU with two thousand files.
constexpr int kRefreshMs = 60000;
constexpr int kMinutesPerHour = 60;
constexpr int kMinutesPerDay = 24 * 60;
constexpr int kAlmostUsed = 80;
constexpr int kPercent = 100;
constexpr int kLimitBarHeight = 6;
constexpr double kSmallestCost = 0.01;
constexpr char kLedgerFile[] = "agent-usage.json";
enum Column { Name, Tokens, Cost, ColumnCount };

// 一條低優先權的執行緒：第一次要讀的可能有好幾 GB / One low-priority thread, since the first reading can be several gigabytes.
QThreadPool* usagePool() {
    static QThreadPool* pool = createWorkerPool(1, QThread::LowPriority);
    return pool;
}

QString lineName(const UsageLine& line, UsageGroup group) {
    if (line.name.isEmpty()) {
        // 沒有寫模型的，至少知道是哪個代理 / Without a model, at least the agent is known.
        return line.agent.isEmpty() ? AgentUsageView::tr("unknown") : line.agent;
    }
    if (group == UsageGroup::Day) {
        return QLocale().toString(QDate::fromString(line.name, Qt::ISODate), QLocale::ShortFormat);
    }
    const QString last = QFileInfo(line.name).fileName();
    return group == UsageGroup::Project && !last.isEmpty() ? last : line.name;
}

QString windowText(int minutes) {
    return minutes % kMinutesPerDay == 0 ? AgentUsageView::tr("%1 days").arg(minutes / kMinutesPerDay) : AgentUsageView::tr("%1 hours").arg(minutes / kMinutesPerHour);
}

QString resetText(const QDateTime& time) {
    const QDateTime local = time.toLocalTime();
    return local.date() == QDate::currentDate() ? QLocale().toString(local.time(), QLocale::ShortFormat) : QLocale().toString(local, QLocale::ShortFormat);
}

QWidget* limitRow(const AgentLimit& limit, QWidget* parent) {
    auto* row = new QWidget(parent);
    auto* layout = new QVBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(toolBarSpacing() / 2);
    const int used = std::clamp(qRound(limit.usedPercent), 0, kPercent);
    auto* text = new QLabel(AgentUsageView::tr("%1, %2: %3% used, resets %4").arg(limit.agent, windowText(limit.windowMinutes)).arg(used).arg(resetText(limit.resetsAt)), row);
    text->setWordWrap(true);
    text->setToolTip(AgentUsageView::tr("Reported %1").arg(QLocale().toString(limit.seen.toLocalTime(), QLocale::ShortFormat)));
    auto* bar = new QProgressBar(row);
    bar->setRange(0, kPercent);
    bar->setValue(used);
    bar->setTextVisible(false);
    bar->setFixedHeight(kLimitBarHeight);
    if (used >= kAlmostUsed) {
        QPalette palette = bar->palette();
        palette.setColor(QPalette::Highlight, toneColor(IconTone::Warning));
        bar->setPalette(palette);
    }
    layout->addWidget(text);
    layout->addWidget(bar);
    return row;
}

}  // namespace

QString costText(const UsageTotal& total) {
    if (total.cost <= 0) {
        return total.unpriced > 0 ? AgentUsageView::tr("unknown") : QStringLiteral("$0");
    }
    const QString cost = total.cost < kSmallestCost ? QStringLiteral("<$0.01") : u'$' + QLocale().toString(total.cost, 'f', 2);
    return total.unpriced > 0 ? cost + u'+' : cost;
}

QString usageDetails(const UsageTotal& total) {
    const QLocale locale;
    QString text = AgentUsageView::tr("Input %1\nWritten to the cache %2\nRead from the cache %3\nOutput %4")
                       .arg(locale.toString(total.input), locale.toString(total.cacheWrite), locale.toString(total.cacheRead), locale.toString(total.output));
    if (total.unpriced > 0) {
        text += u'\n' + AgentUsageView::tr("The cost leaves out %1 tokens of models whose price is not known.").arg(locale.toString(total.unpriced));
    }
    return text;
}

AgentUsageView::AgentUsageView(QString configFolder, QWidget* parent)
    : QWidget(parent), configFolder_(std::move(configFolder)), folders_(UsageFolders::ofThisComputer()),
      timer_(new QTimer(this)), range_(new QComboBox(this)), scope_(new QComboBox(this)), group_(new QComboBox(this)), total_(new QLabel(this)),
      progress_(new QLabel(this)), list_(new QTreeWidget(this)), limits_(new QWidget(this)), limitRows_(new QVBoxLayout(limits_)), claudeLimits_(new QToolButton(this)) {
    setObjectName(QStringLiteral("agentUsage"));
    total_->setObjectName(QStringLiteral("usageTotal"));
    total_->setWordWrap(true);
    QFont strong = total_->font();
    strong.setBold(true);
    total_->setFont(strong);
    progress_->hide();
    createList();
    auto* note = new QLabel(tr("Estimated at the API prices of %1. A subscription is billed differently.").arg(QLocale().toString(pricesAsOf(), QLocale::ShortFormat)), this);
    note->setWordWrap(true);
    note->setEnabled(false);
    limits_->setObjectName(QStringLiteral("usageLimits"));
    limitRows_->setContentsMargins(0, 0, 0, 0);
    claudeLimits_->setText(tr("Show Claude Code's limits…"));
    claudeLimits_->setObjectName(QStringLiteral("claudeLimits"));
    claudeLimits_->hide();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(createFilters());
    layout->addWidget(total_);
    layout->addWidget(progress_);
    layout->addWidget(list_, 1);
    layout->addWidget(note);
    layout->addWidget(limits_);
    layout->addWidget(claudeLimits_);
    timer_->setInterval(kRefreshMs);
    connect(timer_, &QTimer::timeout, this, [this] {
        if (window()->isActiveWindow()) {
            refresh();
        }
    });
    connect(claudeLimits_, &QToolButton::clicked, this, &AgentUsageView::claudeLimitsRequested);
    showUsage();
}

QLayout* AgentUsageView::createFilters() {
    range_->setObjectName(QStringLiteral("usageRange"));
    range_->addItem(tr("Today"), 1);
    range_->addItem(tr("7 days"), 7);
    range_->addItem(tr("30 days"), 30);
    range_->addItem(tr("All time"), 0);
    scope_->setObjectName(QStringLiteral("usageScope"));
    scope_->addItems({tr("All projects"), tr("This project")});
    group_->setObjectName(QStringLiteral("usageGroup"));
    group_->addItem(tr("By model"), static_cast<int>(UsageGroup::Model));
    group_->addItem(tr("By agent"), static_cast<int>(UsageGroup::Agent));
    group_->addItem(tr("By project"), static_cast<int>(UsageGroup::Project));
    group_->addItem(tr("By day"), static_cast<int>(UsageGroup::Day));
    auto* again = new QToolButton(this);
    again->setText(tr("Refresh"));
    showIconOnly(again, IconId::Refresh);
    auto* bar = new QHBoxLayout;
    bar->setSpacing(toolBarSpacing());
    for (QComboBox* box : {range_, scope_, group_}) {
        // 寬度照文字分配，窄的時候一起縮 / The width is shared by the length of the text, and all shrink together.
        const int wanted = box->sizeHint().width();
        box->setMinimumContentsLength(1);
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        bar->addWidget(box, wanted);
    }
    bar->addWidget(again);
    connect(again, &QToolButton::clicked, this, &AgentUsageView::refresh);
    connect(range_, &QComboBox::currentIndexChanged, this, &AgentUsageView::rangeChanged);
    connect(scope_, &QComboBox::currentIndexChanged, this, &AgentUsageView::showUsage);
    connect(group_, &QComboBox::currentIndexChanged, this, &AgentUsageView::showUsage);
    return bar;
}

void AgentUsageView::createList() {
    list_->setObjectName(QStringLiteral("usageList"));
    list_->setHeaderLabels({tr("Name"), tr("Tokens"), tr("Cost")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(Name, QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(Tokens, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(Cost, QHeaderView::ResizeToContents);
}

void AgentUsageView::rangeChanged() {
    showUsage();
    // 更長的範圍可能要多讀一些檔案；正在讀的先停下來 / A longer range may need more files, so the reading under way stops first.
    if (cancelled_) {
        *cancelled_ = true;
    }
    refresh();
}

AgentUsageView::~AgentUsageView() {
    if (cancelled_) {
        *cancelled_ = true;
    }
}

void AgentUsageView::setProject(const QString& root) {
    project_ = root;
    showUsage();
}

void AgentUsageView::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    timer_->start();
    refresh();
}

void AgentUsageView::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    timer_->stop();
    again_ = false;
    if (cancelled_) {
        *cancelled_ = true;
    }
    books_.reset();
    report_ = {};
    totals_.clear();
    showUsage();
}

QDate AgentUsageView::from() const {
    const int days = range_->currentData().toInt();
    return days > 0 ? QDate::currentDate().addDays(1 - days) : QDate();
}

void AgentUsageView::setConversations(const QSet<QString>& conversations) {
    const bool isNew = !conversations_.contains(conversations);
    conversations_ = conversations;
    if (isNew) {
        refresh();
    }
}

void AgentUsageView::refresh() {
    if (!isVisible()) {
        return;
    }
    if (cancelled_) {
        again_ = true;
        return;
    }
    if (!books_) {
        books_ = std::make_shared<Books>();
    }
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<UsageReport>(this);
    connect(watcher, &QFutureWatcherBase::resultReadyAt, this, [this, watcher, cancelled = cancelled_](int index) {
        if (!*cancelled) {
            take(watcher->resultAt(index));
        }
    });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        cancelled_.reset();
        progress_->hide();
        if (std::exchange(again_, false)) {
            refresh();
        }
    });
    const QDate first = from();
    watcher->setFuture(QtConcurrent::run(usagePool(), [books = books_, cancelled = cancelled_, folders = folders_, config = QDir(configFolder_),
                                                       since = first.isValid() ? first.startOfDay() : QDateTime(), conversations = conversations_](QPromise<UsageReport>& promise) {
        const QString file = config.filePath(QLatin1StringView(kLedgerFile));
        const auto send = [&promise, &config](UsageReport report) {
            report.limits.append(readClaudeLimits(config.filePath(QLatin1StringView(kClaudeLimitsFile))));
            promise.addResult(std::move(report));
        };
        if (!std::exchange(books->loaded, true)) {
            books->ledger = UsageLedger::load(file);
        }
        if (books->ledger.update(findUsageSources(folders), since, conversations, *cancelled, send)) {
            books->ledger.save(file);
        }
        UsageReport report = books->ledger.report();
        report.finished = true;
        send(std::move(report));
    }));
}

void AgentUsageView::take(const UsageReport& report) {
    report_ = report;
    totals_ = conversationTotals(report.rows);
    progress_->setText(tr("Reading the agents' logs… %1%").arg(report.percent));
    progress_->setVisible(!report.finished);
    showUsage();
    showLimits();
    emit updated();
}

void AgentUsageView::showUsage() {
    const auto group = static_cast<UsageGroup>(group_->currentData().toInt());
    const bool here = scope_->currentIndex() == 1 && !project_.isEmpty();
    UsageTotal all;
    list_->clear();
    for (const UsageLine& line : summarizeUsage(report_.rows, {from(), here ? project_ : QString()}, group)) {
        auto* item = new QTreeWidgetItem(list_, {lineName(line, group), line.total.tokens() == 0 ? QStringLiteral("–") : shortCount(line.total.tokens()), costText(line.total)});
        item->setTextAlignment(Tokens, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(Cost, Qt::AlignRight | Qt::AlignVCenter);
        const QString title = line.agent.isEmpty() ? QDir::toNativeSeparators(line.name) : line.agent + QStringLiteral(" · ") + line.name;
        for (int column = 0; column < ColumnCount; ++column) {
            item->setToolTip(column, title + u'\n' + usageDetails(line.total));
        }
        all += line.total;
    }
    total_->setText(all.isEmpty() ? tr("No use of an agent was found on this computer.") : tr("%1 tokens, about %2").arg(shortCount(all.tokens()), costText(all)));
    total_->setToolTip(all.isEmpty() ? QString() : usageDetails(all));
}

void AgentUsageView::showLimits() {
    while (QLayoutItem* old = limitRows_->takeAt(0)) {
        delete old->widget();
        delete old;
    }
    const QDateTime now = QDateTime::currentDateTimeUtc();
    bool claude = false;
    for (const AgentLimit& limit : std::as_const(report_.limits)) {
        claude = claude || limit.agent == QLatin1StringView(kClaudeCode);
        // 重置之後還沒有新的回報 / It was reset and nothing newer has been reported.
        if (limit.resetsAt > now && limit.windowMinutes > 0) {
            limitRows_->addWidget(limitRow(limit, limits_));
        }
    }
    const bool usesClaude = std::any_of(report_.rows.cbegin(), report_.rows.cend(), [](const UsageRow& row) { return row.agent == QLatin1StringView(kClaudeCode); });
    claudeLimits_->setVisible(usesClaude && !claude);
}

}  // namespace je
