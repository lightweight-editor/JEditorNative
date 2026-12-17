#include "ui/SearchPanel.h"

#include "core/FileIndex.h"
#include "ui/LocationsPanel.h"

#include <QCheckBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QVBoxLayout>

namespace je {

SearchPanel::SearchPanel(FileIndex* index, QWidget* parent)
    : QWidget(parent),
      index_(index),
      search_(new ProjectSearch(this)),
      input_(new QLineEdit(this)),
      caseSensitive_(new QCheckBox(tr("Match case"), this)),
      wholeWord_(new QCheckBox(tr("Words"), this)),
      regex_(new QCheckBox(tr("Regex"), this)),
      status_(new QLabel(this)),
      results_(new LocationsPanel(this)) {
    input_->setPlaceholderText(tr("Find in files"));
    input_->setClearButtonEnabled(true);
    auto* bar = new QHBoxLayout;
    bar->addWidget(input_, 1);
    bar->addWidget(caseSensitive_);
    bar->addWidget(wholeWord_);
    bar->addWidget(regex_);
    bar->addWidget(status_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 0);
    layout->addLayout(bar);
    layout->addWidget(results_);
    connect(input_, &QLineEdit::returnPressed, this, &SearchPanel::startSearch);
    connect(search_, &ProjectSearch::finished, this, &SearchPanel::onFinished);
    connect(results_, &LocationsPanel::locationActivated, this, &SearchPanel::locationActivated);
    connect(index_, &FileIndex::ready, this, [this] {
        if (waitingForIndex_) {
            waitingForIndex_ = false;
            startSearch();
        }
    });
}

void SearchPanel::focusSearch(const QString& text) {
    if (!text.isEmpty() && !text.contains(u'\n')) {
        input_->setText(text);
    }
    input_->setFocus();
    input_->selectAll();
}

void SearchPanel::startSearch() {
    SearchOptions options;
    options.text = input_->text();
    options.caseSensitive = caseSensitive_->isChecked();
    options.wholeWord = wholeWord_->isChecked();
    options.regex = regex_->isChecked();
    QString error;
    const std::optional<QRegularExpression> pattern = buildSearchPattern(options, &error);
    if (!pattern) {
        status_->setText(error);
        return;
    }
    if (!index_->isReady()) {
        // 檔案清單還在建立，建好之後自動開始 / The file list is still being built; search once it is ready.
        waitingForIndex_ = true;
        status_->setText(tr("Indexing files…"));
        return;
    }
    status_->setText(tr("Searching…"));
    search_->start(index_->root(), index_->files(), *pattern);
}

void SearchPanel::onFinished(const QList<SearchHit>& hits, bool truncated) {
    const QDir root(index_->root());
    QList<LocationItem> items;
    items.reserve(hits.size());
    for (const SearchHit& hit : hits) {
        items.append({QDir::cleanPath(root.filePath(hit.path)), hit.line, hit.column, hit.length, hit.lineText});
    }
    status_->setText(truncated ? tr("Stopped at %1 results").arg(hits.size()) : QString());
    results_->setLocations(tr("'%1'").arg(input_->text()), items, index_->root());
}

}  // namespace je
