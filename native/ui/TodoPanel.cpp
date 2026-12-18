#include "ui/TodoPanel.h"

#include "core/FileIndex.h"
#include "core/TodoScan.h"
#include "ui/LocationsPanel.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QVBoxLayout>

namespace je {

TodoPanel::TodoPanel(FileIndex* index, QWidget* parent)
    : QWidget(parent), index_(index), search_(new ProjectSearch(this)), results_(new LocationsPanel(this)),
      summary_(new QLabel(this)), scope_(new QComboBox(this)) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    auto* refreshButton = new QToolButton(this);
    refreshButton->setText(tr("Refresh"));
    scope_->addItems({tr("Project"), tr("Sources"), tr("Tests")});
    bar->addWidget(scope_);
    bar->addWidget(summary_, 1);
    bar->addWidget(refreshButton);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(results_);
    connect(results_, &LocationsPanel::locationActivated, this, &TodoPanel::locationActivated);
    connect(refreshButton, &QToolButton::clicked, this, &TodoPanel::refresh);
    connect(scope_, &QComboBox::currentIndexChanged, this, &TodoPanel::refresh);
    search_->setTaskTitle(tr("TODO"));
    connect(search_, &ProjectSearch::finished, this, &TodoPanel::showHits);
    connect(search_, &ProjectSearch::cancelled, this, [this] {
        summary_->setText(tr("Search cancelled"));
        stale_ = true;
    });
    connect(index_, &FileIndex::cancelled, this, [this] { summary_->setText(tr("Indexing cancelled")); });
    connect(index_, &FileIndex::rebuilding, this, [this] {
        search_->cancel();
        results_->clear();
        summary_->clear();
        stale_ = true;
    });
    connect(index_, &FileIndex::ready, this, &TodoPanel::markStale);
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
        if (index_->root().isEmpty()) {
            return;
        }
        if (!index_->isIndexing()) {
            index_->refresh();
        }
        summary_->setText(tr("Indexing project files…"));
        return;
    }
    stale_ = false;
    results_->clear();
    summary_->setText(tr("Searching…"));
    const auto scope = static_cast<ProjectScope>(scope_->currentIndex());
    search_->start(index_->root(), index_->files(scope), todoPattern(), {{}, {}, true});
}

void TodoPanel::showHits(const QList<SearchHit>& hits, bool truncated) {
    QList<LocationItem> items;
    items.reserve(hits.size());
    const QDir root(index_->root());
    for (const auto& hit : hits) {
        items.append({QDir::cleanPath(root.filePath(hit.path)), hit.line, hit.column, hit.length, hit.lineText});
    }
    results_->setLocations({}, items, index_->root());
    const int count = static_cast<int>(items.size());
    summary_->setText(truncated ? tr("%n item(s), list truncated", nullptr, count) : tr("%n item(s)", nullptr, count));
}

}  // namespace je
