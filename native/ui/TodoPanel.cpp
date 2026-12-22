#include "ui/TodoPanel.h"

#include "core/FileIndex.h"
#include "core/Settings.h"
#include "core/TodoScan.h"
#include "ui/IconButton.h"
#include "ui/LocationsPanel.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kPatternsWidth = 320;
constexpr int kPatternsHeight = 260;

struct TodoWords {
    QStringList words;
    bool caseSensitive = false;
};

TodoWords loadTodoWords() {
    const std::unique_ptr<QSettings> settings = openSettings();
    const bool caseSensitive = settings->value(QLatin1StringView(kTodoCaseSensitiveKey), false).toBool();
    const QStringList stored = settings->value(QLatin1StringView(kTodoWordsKey), defaultTodoWords()).toStringList();
    return {cleanTodoWords(stored, caseSensitive), caseSensitive};
}

void saveTodoWords(const TodoWords& todo) {
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(QLatin1StringView(kTodoWordsKey), todo.words);
    settings->setValue(QLatin1StringView(kTodoCaseSensitiveKey), todo.caseSensitive);
}

}  // namespace

TodoPanel::TodoPanel(FileIndex* index, QWidget* parent)
    : QWidget(parent), index_(index), search_(new ProjectSearch(this)), results_(new LocationsPanel(this)),
      summary_(new QLabel(this)), scope_(new QComboBox(this)) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    bar->setSpacing(toolBarSpacing());
    auto* refreshButton = new QToolButton(this);
    refreshButton->setText(tr("Refresh"));
    showIconOnly(refreshButton, IconId::Refresh);
    auto* patternsButton = new QToolButton(this);
    patternsButton->setText(tr("Patterns…"));
    patternsButton->setToolTip(tr("Choose the words the TODO tool window looks for"));
    showIconOnly(patternsButton, IconId::Settings);
    scope_->addItems({tr("Project"), tr("Sources"), tr("Tests")});
    bar->addWidget(scope_);
    bar->addWidget(summary_, 1);
    bar->addWidget(patternsButton);
    bar->addWidget(refreshButton);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(results_);
    connect(results_, &LocationsPanel::locationActivated, this, &TodoPanel::locationActivated);
    connect(refreshButton, &QToolButton::clicked, this, &TodoPanel::refresh);
    connect(patternsButton, &QToolButton::clicked, this, &TodoPanel::editPatterns);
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
    // 每次搜尋都重讀字詞：設定可能從匯入的設定檔換掉了 / Re-read the words on every search: an imported
    // settings file may have replaced them.
    const TodoWords todo = loadTodoWords();
    search_->start(index_->root(), index_->files(scope), todoPatternFor(todo.words, todo.caseSensitive), {{}, {}, true});
}

void TodoPanel::editPatterns() {
    const TodoWords todo = loadTodoWords();
    // 不用 exec()：巢狀事件迴圈期間面板可能被關掉 / Not exec(): the panel may be destroyed during a nested loop.
    auto* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("TODO Patterns"));
    dialog->resize(scaled(kPatternsWidth), scaled(kPatternsHeight));
    auto* note = new QLabel(tr("One word per line, matched as plain text in comments (at most %1).").arg(kMaxTodoWords), dialog);
    note->setWordWrap(true);
    auto* words = new QPlainTextEdit(todo.words.join(u'\n'), dialog);
    words->setLineWrapMode(QPlainTextEdit::NoWrap);
    auto* caseSensitive = new QCheckBox(tr("Case sensitive"), dialog);
    caseSensitive->setChecked(todo.caseSensitive);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults,
                                         dialog);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, dialog, [words, caseSensitive] {
        words->setPlainText(defaultTodoWords().join(u'\n'));
        caseSensitive->setChecked(false);
    });
    auto* layout = new QVBoxLayout(dialog);
    layout->addWidget(note);
    layout->addWidget(words, 1);
    layout->addWidget(caseSensitive);
    layout->addWidget(buttons);
    connect(dialog, &QDialog::accepted, this, [this, words, caseSensitive] {
        const bool sensitive = caseSensitive->isChecked();
        saveTodoWords({cleanTodoWords(words->toPlainText().split(u'\n'), sensitive), sensitive});
        markStale();
    });
    dialog->open();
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
