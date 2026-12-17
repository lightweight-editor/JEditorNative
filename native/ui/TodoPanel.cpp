#include "ui/TodoPanel.h"

#include "core/FileIndex.h"
#include "core/TodoScan.h"

#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kLineRole = Qt::UserRole + 2;
constexpr int kColumnRole = Qt::UserRole + 3;

}  // namespace

TodoPanel::TodoPanel(FileIndex* index, QWidget* parent)
    : QWidget(parent), index_(index), search_(new ProjectSearch(this)), tree_(new QTreeWidget(this)), summary_(new QLabel(this)) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(4, 2, 4, 2);
    auto* refreshButton = new QToolButton(this);
    refreshButton->setText(tr("Refresh"));
    bar->addWidget(summary_, 1);
    bar->addWidget(refreshButton);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(tree_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    connect(refreshButton, &QToolButton::clicked, this, &TodoPanel::refresh);
    connect(search_, &ProjectSearch::finished, this, &TodoPanel::showHits);
    connect(index_, &FileIndex::projectChanged, this, [this] {
        search_->cancel();
        tree_->clear();
        summary_->clear();
        stale_ = true;
    });
    connect(index_, &FileIndex::ready, this, &TodoPanel::markStale);
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        if (item->data(0, kLineRole).isValid()) {
            emit locationActivated(item->data(0, kPathRole).toString(), item->data(0, kLineRole).toInt(),
                                   item->data(0, kColumnRole).toInt());
        }
    });
}

void TodoPanel::markStale() {
    stale_ = true;
    if (isVisible()) {
        refresh();
    }
}

void TodoPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (stale_) {
        refresh();
    }
}

void TodoPanel::refresh() {
    if (!index_->isReady()) {
        summary_->setText(tr("Indexing project files…"));
        return;
    }
    stale_ = false;
    summary_->setText(tr("Searching…"));
    search_->start(index_->root(), index_->files(), todoPattern(), {{}, {}, true});
}

void TodoPanel::showHits(const QList<SearchHit>& hits, bool truncated) {
    tree_->setUpdatesEnabled(false);
    tree_->clear();
    QTreeWidgetItem* fileItem = nullptr;
    QString currentPath;
    int count = 0;
    const QDir root(index_->root());
    for (const SearchHit& hit : hits) {
        if (hit.path != currentPath) {
            currentPath = hit.path;
            // 搜尋結果的路徑相對於專案根目錄 / Search hits carry paths relative to the project root.
            fileItem = new QTreeWidgetItem(tree_, {hit.path});
        }
        auto* item = new QTreeWidgetItem(fileItem, {QStringLiteral("%1: %2").arg(hit.line + 1).arg(hit.lineText.trimmed())});
        item->setData(0, kPathRole, root.filePath(hit.path));
        item->setData(0, kLineRole, hit.line);
        item->setData(0, kColumnRole, hit.column);
        ++count;
    }
    tree_->expandAll();
    tree_->setUpdatesEnabled(true);
    summary_->setText(truncated ? tr("%n item(s), list truncated", nullptr, count) : tr("%n item(s)", nullptr, count));
}

}  // namespace je
