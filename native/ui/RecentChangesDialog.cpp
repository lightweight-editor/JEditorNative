#include "ui/RecentChangesDialog.h"

#include "ui/DiffView.h"
#include "ui/ItemViewKeys.h"
#include "ui/UiMetrics.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kDialogWidth = 960;
constexpr int kDialogHeight = 560;
constexpr int kListStretch = 2;
constexpr int kPreviewStretch = 3;
constexpr int kSetRole = Qt::UserRole;
constexpr int kEventRole = Qt::UserRole + 1;
constexpr int kTitleColumn = 0;
constexpr int kTimeColumn = 1;
// 標題裡最多列出幾個檔名，其餘只算數量 / At most this many file names in a title; the rest are counted.
constexpr int kNamesInTitle = 3;

template <class T, class Callback>
void watch(QObject* context, QFuture<T> future, Callback callback) {
    auto* watcher = new QFutureWatcher<T>(context);
    QObject::connect(watcher, &QFutureWatcherBase::finished, context, [watcher, callback] {
        watcher->deleteLater();
        callback(watcher->future().result());
    });
    watcher->setFuture(future);
}

QString dayHeading(const QDate& day) {
    const QDate today = QDate::currentDate();
    if (day == today) {
        return RecentChangesDialog::tr("Today");
    }
    if (day == today.addDays(-1)) {
        return RecentChangesDialog::tr("Yesterday");
    }
    return QLocale().toString(day, QLocale::LongFormat);
}

}  // namespace

RecentChangesDialog::RecentChangesDialog(LocalHistory* history, const QString& projectRoot, Hooks hooks, QWidget* parent)
    : QDialog(parent), history_(history), root_(projectRoot), hooks_(std::move(hooks)), tree_(new QTreeWidget(this)),
      splitter_(new QSplitter(Qt::Horizontal, this)), placeholder_(new QLabel(tr("Loading…"))),
      open_(new QPushButton(tr("Show Local History"), this)), revert_(new QPushButton(tr("Revert…"), this)) {
    setWindowTitle(tr("Recent Changes"));
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    tree_->setObjectName(QStringLiteral("recentChanges"));
    tree_->setColumnCount(2);
    tree_->setHeaderHidden(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(kTitleColumn, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(kTimeColumn, QHeaderView::ResizeToContents);
    tree_->setUniformRowHeights(true);
    activateOnReturn(tree_);
    auto* previewHost = new QWidget(splitter_);
    auto* previewLayout = new QVBoxLayout(previewHost);
    previewLayout->setContentsMargins(0, 0, 0, 0);
    placeholder_->setParent(previewHost);
    placeholder_->setAlignment(Qt::AlignCenter);
    placeholder_->setWordWrap(true);
    previewLayout->addWidget(placeholder_);
    splitter_->addWidget(tree_);
    splitter_->addWidget(previewHost);
    splitter_->setStretchFactor(0, kListStretch);
    splitter_->setStretchFactor(1, kPreviewStretch);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* row = new QHBoxLayout;
    row->addWidget(open_);
    row->addWidget(revert_);
    row->addStretch(1);
    row->addWidget(buttons);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(splitter_, 1);
    layout->addLayout(row);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(tree_, &QTreeWidget::currentItemChanged, this, &RecentChangesDialog::preview);
    connect(tree_, &QTreeWidget::itemActivated, this, &RecentChangesDialog::openSelected);
    connect(open_, &QPushButton::clicked, this, &RecentChangesDialog::openSelected);
    connect(revert_, &QPushButton::clicked, this, &RecentChangesDialog::revertSelected);
    setBusy(true);
    watch(this, history_->recentChangesAsync(root_), [this](const QList<HistoryChangeSet>& sets) {
        populate(sets);
        setBusy(false);
    });
}

void RecentChangesDialog::setBusy(bool busy) {
    busy_ = busy;
    tree_->setEnabled(!busy);
    open_->setEnabled(!busy && currentSet() != nullptr);
    revert_->setEnabled(!busy && currentSet() != nullptr);
}

QString RecentChangesDialog::title(const HistoryChangeSet& set) const {
    if (!set.label.isEmpty()) {
        return set.label;
    }
    QStringList names;
    for (const HistoryEvent& event : set.events) {
        if (names.size() == kNamesInTitle) {
            names.append(tr("%n more", nullptr, static_cast<int>(set.events.size()) - kNamesInTitle));
            break;
        }
        names.append(QFileInfo(event.filePath).fileName());
    }
    return names.join(QStringLiteral(", "));
}

void RecentChangesDialog::populate(const QList<HistoryChangeSet>& sets) {
    sets_ = sets;
    tree_->clear();
    QTreeWidgetItem* heading = nullptr;
    QDate day;
    for (int i = 0; i < sets_.size(); ++i) {
        const HistoryChangeSet& set = sets_.at(i);
        const QDateTime local = set.time.toLocalTime();
        if (heading == nullptr || local.date() != day) {
            day = local.date();
            heading = new QTreeWidgetItem(tree_, {dayHeading(day)});
            heading->setFlags(Qt::ItemIsEnabled);
            heading->setData(kTitleColumn, kSetRole, -1);
            heading->setExpanded(true);
        }
        auto* item = new QTreeWidgetItem(heading, {title(set), QLocale().toString(local.time(), QLocale::ShortFormat)});
        item->setData(kTitleColumn, kSetRole, i);
        item->setData(kTitleColumn, kEventRole, -1);
        for (int e = 0; e < set.events.size(); ++e) {
            auto* file = new QTreeWidgetItem(item, {QDir(root_).relativeFilePath(set.events.at(e).filePath)});
            file->setData(kTitleColumn, kSetRole, i);
            file->setData(kTitleColumn, kEventRole, e);
        }
        if (tree_->currentItem() == nullptr) {
            tree_->setCurrentItem(item);
        }
    }
    if (sets_.isEmpty()) {
        placeholder_->setText(tr("No recent changes: Local History records a file when it is saved or changed on disk."));
    }
}

const HistoryChangeSet* RecentChangesDialog::currentSet() const {
    const QTreeWidgetItem* item = tree_->currentItem();
    const int index = item ? item->data(kTitleColumn, kSetRole).toInt() : -1;
    return item && index >= 0 && index < sets_.size() ? &sets_.at(index) : nullptr;
}

// 選檔案時只有那一筆，選一組時是整組 / A file row means that event; a set row means the whole set.
QList<HistoryEvent> RecentChangesDialog::currentEvents() const {
    const HistoryChangeSet* set = currentSet();
    if (set == nullptr) {
        return {};
    }
    const int event = tree_->currentItem()->data(kTitleColumn, kEventRole).toInt();
    return event >= 0 && event < set->events.size() ? QList<HistoryEvent>{set->events.at(event)} : set->events;
}

void RecentChangesDialog::preview() {
    setBusy(busy_);
    const QList<HistoryEvent> events = currentEvents();
    if (events.isEmpty()) {
        return;
    }
    const HistoryEvent event = events.first();
    const int revision = ++previewRevision_;
    watch(this, history_->changeTextsAsync({event}), [this, revision, event](const QList<HistoryChangeTexts>& texts) {
        if (revision == previewRevision_ && !texts.isEmpty()) {
            showPreview(texts.first(), event.revision.time);
        }
    });
}

void RecentChangesDialog::showPreview(const HistoryChangeTexts& texts, const QDateTime& time) {
    if (diff_ != nullptr) {
        diff_->deleteLater();
        diff_ = nullptr;
    }
    if (!texts.valid) {
        placeholder_->setText(tr("This revision could not be read."));
        placeholder_->show();
        return;
    }
    placeholder_->hide();
    QWidget* host = placeholder_->parentWidget();
    const QString before = texts.hasBefore ? tr("Before") : tr("No earlier revision");
    const QString after = QLocale().toString(time.toLocalTime(), QLocale::ShortFormat);
    diff_ = new DiffView(host, before, texts.before, after, texts.after, DiffView::Mode::Revisions);
    host->layout()->addWidget(diff_);
}

void RecentChangesDialog::openSelected() {
    const QList<HistoryEvent> events = currentEvents();
    if (events.isEmpty() || busy_ || !hooks_.showHistory) {
        return;
    }
    // 先關掉自己，Local History 視窗才不會被這個對話框擋住 / Close first so this dialog does not block Local History.
    accept();
    hooks_.showHistory(events.first().filePath, events.first().revision.time);
}

void RecentChangesDialog::revertSelected() {
    const QList<HistoryEvent> events = currentEvents();
    if (events.isEmpty() || busy_ || !hooks_.restore) {
        return;
    }
    if (QMessageBox::question(this, tr("Revert"),
                              tr("Revert %n file(s) to their content before this change?", nullptr, static_cast<int>(events.size())),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    setBusy(true);
    watch(this, history_->changeTextsAsync(events), [this](const QList<HistoryChangeTexts>& texts) {
        setBusy(false);
        int skipped = 0;
        for (const HistoryChangeTexts& text : texts) {
            if (text.valid && text.hasBefore) {
                hooks_.restore(text.filePath, text.before);
            } else {
                ++skipped;
            }
        }
        if (skipped > 0) {
            QMessageBox::information(this, tr("Revert"), tr("%n file(s) had no earlier revision to revert to.", nullptr, skipped));
        }
        accept();
    });
}

}  // namespace je
