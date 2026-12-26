#include "ui/SearchPanel.h"

#include "core/FileIndex.h"
#include "core/LspTypes.h"
#include "ui/CodeEditor.h"
#include "ui/IconButton.h"
#include "ui/LocationsPanel.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QToolButton>
#include <QVBoxLayout>

namespace je {

namespace {

enum ScopeChoice { Project, Directory, OpenFiles, Sources, Tests };
constexpr int kTaskQueryLength = 96;
constexpr int kSkippedPreview = 20;
constexpr int kPanelPadding = 4;
constexpr int kMaskWidth = 320;

}  // namespace

SearchPanel::SearchPanel(FileIndex* index, QWidget* parent)
    : QWidget(parent),
      index_(index),
      search_(new ProjectSearch(this)),
      input_(new QLineEdit(this)),
      caseSensitive_(new QToolButton(this)),
      wholeWord_(new QToolButton(this)),
      regex_(new QToolButton(this)),
      status_(new QLabel(this)),
      replace_(new QLineEdit(this)),
      replaceAll_(new QToolButton(this)),
      scope_(new QComboBox(this)),
      directory_(new QLineEdit(this)),
      mask_(new QLineEdit(this)),
      results_(new LocationsPanel(this)) {
    status_->setTextFormat(Qt::PlainText);
    input_->setPlaceholderText(tr("Find in files"));
    input_->setClearButtonEnabled(true);
    // 和編輯器的尋找列用同一組圖示 / The same icons as the editor's find bar.
    caseSensitive_->setText(tr("Match case"));
    wholeWord_->setText(tr("Words"));
    regex_->setText(tr("Regex"));
    showIconOnly(caseSensitive_, IconId::MatchCase)->setCheckable(true);
    showIconOnly(wholeWord_, IconId::WholeWord)->setCheckable(true);
    showIconOnly(regex_, IconId::Regex)->setCheckable(true);
    auto* bar = new QHBoxLayout;
    bar->addWidget(input_, 1);
    bar->addWidget(caseSensitive_);
    bar->addWidget(wholeWord_);
    bar->addWidget(regex_);
    bar->addWidget(status_);
    scope_->addItems({tr("Project"), tr("Directory"), tr("Open files"), tr("Sources"), tr("Tests")});
    directory_->setPlaceholderText(tr("Folder or relative path"));
    directory_->hide();
    mask_->setPlaceholderText(tr("File mask, e.g. *.py, !test_*"));
    replace_->setPlaceholderText(tr("Replace with"));
    replaceAll_->setText(tr("Replace All"));
    replaceAll_->setObjectName(QStringLiteral("replaceAllInFiles"));
    auto* scopeBar = new QHBoxLayout;
    scopeBar->addWidget(scope_);
    scopeBar->addWidget(directory_, 1);
    scopeBar->addWidget(mask_, 1);
    mask_->setMaximumWidth(scaled(kMaskWidth));
    scopeBar->addStretch();
    for (QHBoxLayout* row : {bar, scopeBar}) {
        row->setSpacing(toolBarSpacing());
    }
    auto* replaceBar = new QHBoxLayout;
    replaceBar->addWidget(replace_, 1);
    replaceBar->addWidget(replaceAll_);
    replace_->hide();
    replaceAll_->hide();
    auto* layout = new QVBoxLayout(this);
    const int padding = scaled(kPanelPadding);
    layout->setContentsMargins(padding, padding, padding, 0);
    layout->addLayout(bar);
    layout->addLayout(replaceBar);
    layout->addLayout(scopeBar);
    layout->addWidget(results_);
    wireActions();
}

void SearchPanel::wireActions() {
    for (QLineEdit* field : {input_, directory_, mask_}) {
        connect(field, &QLineEdit::textChanged, this, &SearchPanel::resetSearch);
        connect(field, &QLineEdit::returnPressed, this, &SearchPanel::startSearch);
    }
    for (QToolButton* option : {regex_, caseSensitive_, wholeWord_}) {
        connect(option, &QToolButton::toggled, this, &SearchPanel::resetSearch);
    }
    connect(scope_, &QComboBox::currentIndexChanged, this, &SearchPanel::resetSearch);
    connect(scope_, &QComboBox::currentIndexChanged, this, [this](int index) { directory_->setVisible(index == Directory); });
    connect(replaceAll_, &QToolButton::clicked, this, &SearchPanel::replaceAll);
    connect(search_, &ProjectSearch::cancelled, this, [this] {
        resetSearch();
        status_->setText(tr("Search cancelled"));
    });
    connect(index_, &FileIndex::cancelled, this, [this] {
        if (waitingForIndex_) {
            waitingForIndex_ = false;
            status_->setText(tr("Indexing cancelled"));
        }
    });
    connect(search_, &ProjectSearch::finished, this, &SearchPanel::onFinished);
    connect(results_, &LocationsPanel::locationActivated, this, &SearchPanel::locationActivated);
    connect(index_, &FileIndex::rebuilding, this, [this] {
        if (!job_ && lastPattern_) {
            resetSearch();
            waitingForIndex_ = true;
            status_->setText(tr("Indexing files…"));
        }
    });
    connect(index_, &FileIndex::projectChanged, this, [this] {
        if (job_) {
            job_->cancel();
            job_->disconnect(this);
            job_->deleteLater();
            job_ = nullptr;
            setEnabled(true);
        }
        resetSearch();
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

void SearchPanel::resetSearch() {
    ++request_;
    search_->cancel();
    waitingForIndex_ = false;
    lastPattern_.reset();
    targets_.clear();
    externalTargets_ = 0;
    snapshots_.clear();
    completion_.clear();
    status_->clear();
    status_->setToolTip({});
    replaceAll_->setEnabled(true);
    replaceAll_->setToolTip({});
    results_->clear();
}

void SearchPanel::startSearch() {
    if (job_) {
        return;
    }
    resetSearch();
    const SearchOptions options{input_->text(), caseSensitive_->isChecked(), regex_->isChecked(), wholeWord_->isChecked()};
    QString error;
    const auto pattern = buildSearchPattern(options, &error);
    if (!pattern) {
        status_->setText(error);
        return;
    }
    if (index_->root().isEmpty()) {
        status_->setText(tr("Open a project first"));
        return;
    }
    if (!index_->isReady()) {
        if (!index_->isIndexing()) {
            index_->refresh();
        }
        waitingForIndex_ = true;
        status_->setText(tr("Indexing files…"));
        return;
    }
    replaceAll_->setEnabled(false);
    status_->setText(tr("Searching…"));
    lastPattern_ = pattern;
    lastQuery_ = input_->text();
    SearchScope scope;
    if (scope_->currentIndex() == Directory) {
        const auto path = QDir::fromNativeSeparators(directory_->text().trimmed());
        scope.directory = QDir::cleanPath(QDir(index_->root()).filePath(path));
    }
    scope.mask = mask_->text();
    scope.captureVersions = true;
    const auto paths = filesInScope(scope);
    search_->setTaskTitle(tr("Find in Files") + QStringLiteral(" — ") + lastQuery_.left(kTaskQueryLength));
    search_->start(index_->root(), paths, *pattern, scope);
}

QStringList SearchPanel::filesInScope(SearchScope& scope) {
    const QDir root(index_->root());
    QStringList open;
    // 文字鏡像使用隱式共享。背景搜尋永遠不接觸 QWidget 或 QTextDocument。
    // The text mirror is implicitly shared. Workers never access QWidget or QTextDocument.
    if (openFiles_ && editorFor_) {
        for (const auto& path : openFiles_()) {
            const auto key = pathKey(path);
            auto* editor = editorFor_(path);
            if (!editor || key.isEmpty() || snapshots_.contains(key)) {
                continue;
            }
            snapshots_.insert(key, {path, {}, editor, editor->textRevision()});
            scope.buffers.insert(key, editor->currentText());
            open.append(root.relativeFilePath(path));
        }
    }
    switch (scope_->currentIndex()) {
    case OpenFiles: return open;
    case Sources: return index_->files(ProjectScope::Sources);
    case Tests: return index_->files(ProjectScope::Tests);
    default: return index_->files();
    }
}

void SearchPanel::onFinished(const QList<SearchHit>& hits, bool truncated) {
    const QDir root(index_->root());
    QList<LocationItem> items;
    items.reserve(hits.size());
    QString previous;
    QString path;
    for (const SearchHit& hit : hits) {
        if (previous != hit.path) {
            previous = hit.path;
            path = QDir::cleanPath(root.filePath(hit.path));
            if (!truncated) {
                if (!index_->layout().inPrimaryRoot(path)) {
                    ++externalTargets_;
                }
                targets_.append(hit.diskVersion.isEmpty() ? snapshots_.value(pathKey(path))
                                                          : ReplaceTarget{path, hit.diskVersion, {}, -1});
            }
        }
        items.append({path, hit.line, hit.column, hit.length, hit.lineText});
    }
    snapshots_.clear();
    replaceAll_->setEnabled(!targets_.isEmpty());
    if (truncated) {
        replaceAll_->setToolTip(tr("Narrow the search before replacing truncated results"));
    }
    status_->setText(truncated ? tr("Stopped at %1 results").arg(hits.size()) : completion_);
    results_->setLocations(tr("'%1'").arg(lastQuery_), items, index_->root());
}

void SearchPanel::replaceAll() {
    if (job_) {
        return;
    }
    if (!lastPattern_) {
        startSearch();
        return;
    }
    if (targets_.isEmpty()) {
        return;
    }
    auto* dialog = new QMessageBox(QMessageBox::Question, tr("Replace in Files"),
                                   tr("Replace every match in %n file(s)?", nullptr, static_cast<int>(targets_.size())),
                                   QMessageBox::Yes | QMessageBox::No, this);
    if (externalTargets_ > 0) {
        dialog->setInformativeText(tr("Includes %n file(s) outside the main project folder.", nullptr, externalTargets_));
    }
    dialog->setDefaultButton(QMessageBox::No);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QMessageBox::finished, this, [this, request = request_](int result) {
        if (result == QMessageBox::Yes && request == request_ && !job_) {
            runReplacement();
        }
    });
    dialog->open();
}

void SearchPanel::runReplacement() {
    setEnabled(false);
    status_->setText(tr("Replacing…"));
    job_ = new ReplaceJob(this);
    connect(job_, &ReplaceJob::finished, this, &SearchPanel::onReplaced);
    connect(job_, &ReplaceJob::written, this, &SearchPanel::written);
    job_->start(std::move(targets_), {*lastPattern_, replace_->text(), regex_->isChecked()}, editorFor_);
}

void SearchPanel::openingFile(const QString& path) {
    if (job_) {
        job_->openingFile(path);
    }
}

void SearchPanel::checkOpenFiles() {
    if (job_) {
        job_->checkOpenFiles();
    }
}

void SearchPanel::onReplaced(int count, const QStringList& skipped, bool cancelled) {
    job_->deleteLater();
    job_ = nullptr;
    setEnabled(true);
    if (cancelled) {
        resetSearch();
    } else {
        startSearch();
    }
    completion_ = cancelled ? tr("Cancelled after %n replacement(s)", nullptr, count) : tr("Replaced %n occurrence(s)", nullptr, count);
    if (!skipped.isEmpty()) {
        completion_ += QStringLiteral(" · ") + tr("Skipped %n file(s)", nullptr, static_cast<int>(skipped.size()));
        status_->setToolTip(tr("Changed, invalid or unwritable files were skipped") + u'\n' + skipped.mid(0, kSkippedPreview).join(u'\n'));
    }
    status_->setText(completion_);
}

}  // namespace je
