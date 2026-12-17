#include "ui/SearchPanel.h"

#include "core/FileIndex.h"
#include "core/ReplaceInFiles.h"
#include "ui/CodeEditor.h"
#include "ui/LocationsPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QSaveFile>
#include <QSet>
#include <QStringDecoder>
#include <QStringEncoder>
#include <QToolButton>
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
      replace_(new QLineEdit(this)),
      replaceAll_(new QToolButton(this)),
      scope_(new QComboBox(this)),
      directory_(new QLineEdit(this)),
      mask_(new QLineEdit(this)),
      results_(new LocationsPanel(this)) {
    input_->setPlaceholderText(tr("Find in files"));
    input_->setClearButtonEnabled(true);
    auto* bar = new QHBoxLayout;
    bar->addWidget(input_, 1);
    bar->addWidget(caseSensitive_);
    bar->addWidget(wholeWord_);
    bar->addWidget(regex_);
    bar->addWidget(status_);
    scope_->addItems({tr("Project"), tr("Directory"), tr("Open files")});
    directory_->setPlaceholderText(tr("Folder, relative to the project"));
    directory_->hide();
    mask_->setPlaceholderText(tr("File mask, e.g. *.py, !test_*"));
    replace_->setPlaceholderText(tr("Replace with"));
    replaceAll_->setText(tr("Replace All"));
    auto* scopeBar = new QHBoxLayout;
    scopeBar->addWidget(scope_);
    scopeBar->addWidget(directory_, 1);
    scopeBar->addWidget(mask_, 1);
    auto* replaceBar = new QHBoxLayout;
    replaceBar->addWidget(replace_, 1);
    replaceBar->addWidget(replaceAll_);
    replace_->hide();
    replaceAll_->hide();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 0);
    layout->addLayout(bar);
    layout->addLayout(replaceBar);
    layout->addLayout(scopeBar);
    layout->addWidget(results_);
    connect(scope_, &QComboBox::currentIndexChanged, this, [this](int index) { directory_->setVisible(index == 1); });
    connect(replaceAll_, &QToolButton::clicked, this, &SearchPanel::replaceAll);
    connect(mask_, &QLineEdit::returnPressed, this, &SearchPanel::startSearch);
    connect(directory_, &QLineEdit::returnPressed, this, &SearchPanel::startSearch);
    connect(input_, &QLineEdit::returnPressed, this, &SearchPanel::startSearch);
    connect(search_, &ProjectSearch::finished, this, &SearchPanel::onFinished);
    connect(results_, &LocationsPanel::locationActivated, this, &SearchPanel::locationActivated);
    connect(index_, &FileIndex::projectChanged, this, [this] {
        search_->cancel();
        waitingForIndex_ = false;
        lastPattern_.reset();
        hitFiles_.clear();
        status_->clear();
        results_->clear();
    });
    connect(index_, &FileIndex::ready, this, [this] {
        if (waitingForIndex_) {
            waitingForIndex_ = false;
            startSearch();
        }
    });
}

void SearchPanel::focusReplace(const QString& text) {
    replace_->show();
    replaceAll_->show();
    focusSearch(text);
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
    hitFiles_.clear();
    status_->setText(tr("Searching…"));
    lastPattern_ = pattern;
    lastQuery_ = input_->text();
    const QString directory = scope_->currentIndex() == 1 ? directory_->text().trimmed() : QString();
    search_->start(index_->root(), filesInScope(), *pattern, {directory, mask_->text()});
}

void SearchPanel::onFinished(const QList<SearchHit>& hits, bool truncated) {
    const QDir root(index_->root());
    QList<LocationItem> items;
    items.reserve(hits.size());
    for (const SearchHit& hit : hits) {
        items.append({QDir::cleanPath(root.filePath(hit.path)), hit.line, hit.column, hit.length, hit.lineText});
    }
    status_->setText(truncated ? tr("Stopped at %1 results").arg(hits.size()) : QString());
    hitFiles_.clear();
    QSet<QString> seen;
    for (const LocationItem& item : std::as_const(items)) {
        if (!seen.contains(item.path)) {
            seen.insert(item.path);
            hitFiles_.append(item.path);
        }
    }
    results_->setLocations(tr("'%1'").arg(lastQuery_), items, index_->root());
}

QStringList SearchPanel::filesInScope() const {
    if (scope_->currentIndex() == 2 && openFiles_) {
        // 只找開著的檔案 / Only the open files.
        const QDir root(index_->root());
        QStringList open;
        for (const QString& path : openFiles_()) {
            open.append(root.relativeFilePath(path));
        }
        return open;
    }
    return index_->files();
}

void SearchPanel::replaceAll() {
    // 只換畫面上這次搜尋的結果；搜尋字改過就先重新搜尋 / Replace only the results on screen; search again if the text changed.
    if (!lastPattern_ || hitFiles_.isEmpty() || lastQuery_ != input_->text()) {
        startSearch();
        status_->setText(tr("Search first, then replace the results shown"));
        return;
    }
    const auto answer = QMessageBox::question(this, tr("Replace in Files"),
                                              tr("Replace every match in %n file(s)?", nullptr, static_cast<int>(hitFiles_.size())));
    if (answer != QMessageBox::Yes) {
        return;
    }
    int total = 0;
    QStringList skipped;
    for (const QString& path : std::as_const(hitFiles_)) {
        int count = 0;
        if (!replaceInFile(path, *lastPattern_, &count)) {
            skipped.append(QDir::toNativeSeparators(path));
        }
        total += count;
    }
    status_->setText(tr("Replaced %n occurrence(s)", nullptr, total));
    if (!skipped.isEmpty()) {
        QMessageBox::warning(this, tr("Replace in Files"), tr("These files were not changed (not UTF-8 or not writable):\n%1").arg(skipped.join(u'\n')));
    }
    startSearch();
}

bool SearchPanel::replaceInFile(const QString& path, const QRegularExpression& pattern, int* count) {
    // 開著的檔案經由編輯器改，一個檔案一個復原步驟 / Open files change through their editor: one undo step each.
    if (CodeEditor* editor = editorFor_ ? editorFor_(path) : nullptr) {
        const QString replaced = replaceMatches(editor->currentText(), pattern, replace_->text(), regex_->isChecked(), count);
        editor->replaceAllText(replaced);
        return true;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QByteArray bytes = file.readAll();
    file.close();
    const bool bom = bytes.startsWith("\xEF\xBB\xBF");
    QStringDecoder decoder(QStringDecoder::Utf8);
    QString text = decoder.decode(bom ? bytes.mid(3) : bytes);
    if (decoder.hasError()) {
        return false;
    }
    // 換行符號照原樣保留 / Keep the file's line endings.
    const bool crlf = text.contains(QStringLiteral("\r\n"));
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    QString replaced = replaceMatches(text, pattern, replace_->text(), regex_->isChecked(), count);
    if (crlf) {
        replaced.replace(u'\n', QStringLiteral("\r\n"));
    }
    QByteArray out = QStringEncoder(QStringEncoder::Utf8).encode(replaced);
    if (bom) {
        out.prepend("\xEF\xBB\xBF");
    }
    QSaveFile save(path);
    return save.open(QIODevice::WriteOnly) && save.write(out) == out.size() && save.commit();
}

}  // namespace je
