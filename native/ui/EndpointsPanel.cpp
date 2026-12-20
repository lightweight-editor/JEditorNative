#include "ui/EndpointsPanel.h"
#include "ui/ItemViewKeys.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "ui/UiMetrics.h"
#include "ui/UsagePanel.h"

#include <QDir>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

namespace {

enum Column { kMethod, kPath, kHandler, kFramework, kLocation, kColumnCount };
constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kLineRole = Qt::UserRole + 2;
constexpr int kColumnRole = Qt::UserRole + 3;
// 以 16 像素行高設計的工具列邊距 / Toolbar margins designed at a 16-pixel line height.
constexpr int kBarDesignMarginX = 4;
constexpr int kBarDesignMarginY = 2;

QString frameworkName(HttpEndpoint::Framework framework) {
    switch (framework) {
    case HttpEndpoint::Framework::Flask: return QStringLiteral("Flask");
    case HttpEndpoint::Framework::FastApi: return QStringLiteral("FastAPI");
    case HttpEndpoint::Framework::Django: return QStringLiteral("Django");
    case HttpEndpoint::Framework::Unknown: break;
    }
    return QStringLiteral("HTTP");
}

QTreeWidgetItem* endpointItem(const HttpEndpoint& endpoint, const QDir& root) {
    auto* item = new QTreeWidgetItem;
    item->setText(kMethod, endpoint.methods.isEmpty() ? EndpointsPanel::tr("ANY") : endpoint.methods.join(u", "));
    item->setText(kPath, endpoint.path);
    item->setText(kHandler, endpoint.handler);
    item->setText(kFramework, frameworkName(endpoint.framework));
    item->setText(kLocation, QStringLiteral("%1:%2")
                                 .arg(QDir::toNativeSeparators(root.relativeFilePath(endpoint.file)))
                                 .arg(endpoint.line + 1));
    item->setData(kMethod, kPathRole, endpoint.file);
    item->setData(kMethod, kLineRole, endpoint.line);
    item->setData(kMethod, kColumnRole, endpoint.column);
    return item;
}

}  // namespace

EndpointsPanel::EndpointsPanel(FileIndex* index, std::function<QList<CodeEditor*>()> editors, QWidget* parent)
    : QWidget(parent), index_(index), editors_(std::move(editors)), filter_(new QLineEdit(this)),
      summary_(new QLabel(this)), list_(new QTreeWidget(this)) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(scaled(kBarDesignMarginX), scaled(kBarDesignMarginY), scaled(kBarDesignMarginX),
                            scaled(kBarDesignMarginY));
    filter_->setPlaceholderText(tr("Filter by method, URL or handler"));
    filter_->setClearButtonEnabled(true);
    auto* refreshButton = new QToolButton(this);
    refreshButton->setText(tr("Refresh"));
    bar->addWidget(filter_, 1);
    bar->addWidget(summary_);
    bar->addWidget(refreshButton);
    list_->setColumnCount(kColumnCount);
    list_->setHeaderLabels({tr("Method"), tr("URL"), tr("Handler"), tr("Framework"), tr("Location")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setSortingEnabled(true);
    list_->sortByColumn(kPath, Qt::AscendingOrder);
    list_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(list_);
    connect(refreshButton, &QToolButton::clicked, this, &EndpointsPanel::refresh);
    connect(filter_, &QLineEdit::textChanged, this, &EndpointsPanel::applyFilter);
    activateOnReturn(list_);
    connect(list_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        emit locationActivated(item->data(kMethod, kPathRole).toString(), item->data(kMethod, kLineRole).toInt(),
                               item->data(kMethod, kColumnRole).toInt());
    });
    connect(index_, &FileIndex::rebuilding, this, [this] {
        cancel();
        list_->clear();
        summary_->clear();
        stale_ = true;
    });
    connect(index_, &FileIndex::cancelled, this, [this] { summary_->setText(tr("Indexing cancelled")); });
    connect(index_, &FileIndex::ready, this, &EndpointsPanel::markStale);
}

EndpointsPanel::~EndpointsPanel() {
    cancel();
}

void EndpointsPanel::markStale() {
    stale_ = true;
    if (isVisible()) {
        refresh();
    }
}

void EndpointsPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (stale_) {
        refresh();
    }
}

void EndpointsPanel::cancel() {
    if (cancel_) {
        cancel_->store(true);
        cancel_.reset();
    }
}

void EndpointsPanel::refresh() {
    cancel();
    if (!index_->isReady()) {
        if (!index_->root().isEmpty() && !index_->isIndexing()) {
            index_->refresh();
        }
        summary_->setText(index_->root().isEmpty() ? tr("Open a project to find endpoints") : tr("Indexing project files…"));
        return;
    }
    stale_ = false;
    summary_->setText(tr("Searching…"));
    const auto token = cancel_ = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<EndpointScan>(this);
    BackgroundTasks::instance().watch(watcher, tr("Finding endpoints…"), [token] { token->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token] {
        watcher->deleteLater();
        if (cancel_ != token) {
            return;
        }
        cancel_.reset();
        if (token->load()) {
            summary_->setText(tr("Search cancelled"));
            stale_ = true;
            return;
        }
        display(watcher->future().takeResult());
    });
    watcher->setFuture(QtConcurrent::run(
        [root = index_->root(), files = index_->files(), buffers = usageBuffers(editors_()), token] {
            return scanEndpoints(root, files, buffers, *token);
        }));
}

void EndpointsPanel::display(const EndpointScan& scan) {
    const QDir root(index_->root());
    QList<QTreeWidgetItem*> items;
    items.reserve(scan.endpoints.size());
    for (const auto& endpoint : scan.endpoints) {
        items.append(endpointItem(endpoint, root));
    }
    list_->setUpdatesEnabled(false);
    list_->clear();
    list_->addTopLevelItems(items);
    list_->setUpdatesEnabled(true);
    applyFilter();
    const int count = static_cast<int>(items.size());
    summary_->setText(scan.limited ? tr("%n endpoint(s), list truncated", nullptr, count)
                                   : tr("%n endpoint(s)", nullptr, count));
}

void EndpointsPanel::applyFilter() {
    const QString needle = filter_->text().trimmed();
    for (int i = 0; i < list_->topLevelItemCount(); ++i) {
        auto* item = list_->topLevelItem(i);
        const bool match = needle.isEmpty() || item->text(kMethod).contains(needle, Qt::CaseInsensitive)
                           || item->text(kPath).contains(needle, Qt::CaseInsensitive)
                           || item->text(kHandler).contains(needle, Qt::CaseInsensitive);
        item->setHidden(!match);
    }
}

}  // namespace je
