#include "ui/AgentUsageView.h"

#include "core/ModelPrices.h"
#include "core/PriceUpdates.h"
#include "core/WorkerPools.h"
#include "ui/IconButton.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDir>
#include <QFileInfo>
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
constexpr double kSmallestCost = 0.01;
constexpr char kLedgerFile[] = "agent-usage.json";
enum Column { Name, Tokens, Cost, ColumnCount };

// 一條低優先權的執行緒：第一次要讀的可能有好幾 GB / One low-priority thread, since the first reading can be several gigabytes.
QThreadPool* usagePool() {
    static QThreadPool* pool = createWorkerPool(1, QThread::LowPriority);
    return pool;
}

QString lineName(const UsageLine& line, UsageGroup group) {
    if (group == UsageGroup::Project) {
        return agentFolderLabel(line.name);
    }
    if (line.name.isEmpty()) {
        // 沒有寫模型的，至少知道是哪個代理 / Without a model, at least the agent is known.
        return line.agent.isEmpty() ? AgentUsageView::tr("Agent not recorded") : line.agent;
    }
    if (group == UsageGroup::Day) {
        return QLocale().toString(QDate::fromString(line.name, Qt::ISODate), QLocale::ShortFormat);
    }
    return line.name;
}

}  // namespace

QString agentFolderLabel(const QString& folder) {
    if (folder.isEmpty()) {
        return AgentUsageView::tr("Folder unavailable");
    }
    const QString path = QDir::fromNativeSeparators(folder);
    if (path.endsWith(u":/")) {
        return QDir::toNativeSeparators(path);
    }
    const QString name = QFileInfo(QDir::cleanPath(path)).fileName();
    return name.isEmpty() ? path : name;
}

QString costText(const UsageTotal& total) {
    if (total.cost <= 0) {
        return total.unpriced > 0 ? AgentUsageView::tr("Price unavailable") : QStringLiteral("$0");
    }
    const QString cost = total.cost < kSmallestCost ? QStringLiteral("<$0.01") : u'$' + QLocale().toString(total.cost, 'f', 2);
    return total.unpriced > 0 ? cost + u'+' : cost;
}

QString usageSummary(const UsageTotal& total) {
    const QString tokens = shortCount(total.tokens());
    if (total.cost <= 0 && total.unpriced > 0) {
        return AgentUsageView::tr("%1 tokens, price unavailable").arg(tokens);
    }
    return AgentUsageView::tr("%1 tokens, about %2").arg(tokens, costText(total));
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
      progress_(new QLabel(this)), list_(new QTreeWidget(this)), note_(new QLabel(this)) {
    setObjectName(QStringLiteral("agentUsage"));
    total_->setObjectName(QStringLiteral("usageTotal"));
    total_->setWordWrap(true);
    QFont strong = total_->font();
    strong.setBold(true);
    total_->setFont(strong);
    progress_->hide();
    createList();
    note_->setObjectName(QStringLiteral("usagePrices"));
    note_->setWordWrap(true);
    note_->setEnabled(false);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(createFilters());
    layout->addWidget(total_);
    layout->addWidget(progress_);
    layout->addWidget(list_, 1);
    layout->addWidget(note_);
    connect(&priceCheck_, &QFutureWatcherBase::finished, this, [this] {
        const QDate updated = priceCheck_.result();
        if (updated.isValid() && updated != report_.pricesUpdated) {
            refresh();
        }
    });
    timer_->setInterval(kRefreshMs);
    connect(timer_, &QTimer::timeout, this, [this] {
        if (window()->isActiveWindow()) {
            refresh();
            checkPrices();
        }
    });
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
    again->setObjectName(QStringLiteral("usageRefresh"));
    again->setText(tr("Refresh agent usage and limits"));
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
    connect(again, &QToolButton::clicked, this, &AgentUsageView::manualRefreshRequested);
    connect(this, &AgentUsageView::manualRefreshRequested, this, [this] {
        refresh(UsageScan::RescanClaude);
    });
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
    checkPrices();
}

void AgentUsageView::checkPrices() {
    if (priceCheck_.isRunning() || !priceUpdatesEnabled()) {
        return;
    }
    static QThreadPool* pool = createWorkerPool(1, QThread::LowPriority);
    priceCheck_.setFuture(QtConcurrent::run(pool, [folder = configFolder_] { return updatePrices(folder).updated; }));
}

void AgentUsageView::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    timer_->stop();
    pending_.reset();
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

void AgentUsageView::refresh(UsageScan scan) {
    if (!isVisible()) {
        return;
    }
    if (scan == UsageScan::RescanClaude && progress_->isHidden()) {
        progress_->setText(tr("Reading the agents' logs… %1%").arg(0));
        progress_->show();
    }
    if (cancelled_) {
        if (!pending_ || scan == UsageScan::RescanClaude) {
            pending_ = scan;
        }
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
        if (const auto next = std::exchange(pending_, std::nullopt)) {
            refresh(*next);
        }
    });
    const QDate first = from();
    watcher->setFuture(QtConcurrent::run(usagePool(), [scan, books = books_, cancelled = cancelled_, folders = folders_, config = QDir(configFolder_),
                                                       since = first.isValid() ? first.startOfDay() : QDateTime(), conversations = conversations_](QPromise<UsageReport>& promise) {
        const QString file = config.filePath(QLatin1StringView(kLedgerFile));
        const PriceSnapshot snapshot = cachedPrices(config.path());
        const auto send = [&promise, updated = snapshot.updated](UsageReport report) {
            report.pricesUpdated = updated;
            promise.addResult(std::move(report));
        };
        if (!std::exchange(books->loaded, true)) {
            books->ledger = UsageLedger::load(file);
        }
        books->ledger.setPrices(snapshot.prices);
        if (books->ledger.update(findUsageSources(folders), since, conversations, *cancelled, send, scan)) {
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
    emit updated();
}

void AgentUsageView::showUsage() {
    note_->setText(report_.pricesUpdated.isValid()
                       ? tr("API price estimates updated from models.dev on %1. A subscription is billed differently.").arg(QLocale().toString(report_.pricesUpdated, QLocale::ShortFormat))
                       : tr("Estimated at the built-in API prices of %1. A subscription is billed differently.").arg(QLocale().toString(pricesAsOf(), QLocale::ShortFormat)));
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
    total_->setText(all.isEmpty() ? tr("No use of an agent was found on this computer.") : usageSummary(all));
    total_->setToolTip(all.isEmpty() ? QString() : usageDetails(all));
}

}  // namespace je
