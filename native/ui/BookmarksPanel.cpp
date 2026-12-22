#include "ui/BookmarksPanel.h"
#include "ui/EmptyHint.h"
#include "ui/ItemViewKeys.h"

#include "core/BackgroundTasks.h"
#include "core/NavigationPreview.h"

#include <QAbstractItemModel>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QTreeView>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kColumns = 2;
constexpr int kExpandLimit = 500;

}  // namespace

/// 檔案節點的 id 是 0，行節點以檔案列加一識別。檢視只需建立可見的索引。
/// File nodes use id zero. Line nodes hold their file row plus one. The view indexes visible rows on demand.
class BookmarkModel final : public QAbstractItemModel {
public:
    using QAbstractItemModel::QAbstractItemModel;

    bool replace(QList<BookmarkGroup> groups) {
        beginResetModel();
        groups_ = std::move(groups);
        endResetModel();
        qsizetype total = groups_.size();
        for (const auto& group : std::as_const(groups_)) {
            total += group.lines.size();
            if (total > kExpandLimit) {
                return false;
            }
        }
        return true;
    }

    int columnCount(const QModelIndex& = {}) const override { return kColumns; }

    int rowCount(const QModelIndex& parent = {}) const override {
        if (!parent.isValid()) {
            return static_cast<int>(groups_.size());
        }
        if (parent.column() != 0 || parent.internalId() != 0) {
            return 0;
        }
        return static_cast<int>(groups_.at(parent.row()).lines.size());
    }

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override {
        if (!hasIndex(row, column, parent)) {
            return {};
        }
        return createIndex(row, column, static_cast<quintptr>(parent.row() + 1));
    }

    QModelIndex parent(const QModelIndex& index) const override {
        if (!index.isValid() || !index.internalId()) {
            return {};
        }
        return createIndex(static_cast<int>(index.internalId() - 1), 0, quintptr{0});
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (role != Qt::DisplayRole || orientation != Qt::Horizontal) {
            return {};
        }
        return section ? BookmarksPanel::tr("Line") : BookmarksPanel::tr("Bookmark");
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid()) {
            return {};
        }
        if (index.internalId() == 0) {
            const auto& path = groups_.at(index.row()).path;
            if (role == Qt::ToolTipRole) {
                return QDir::toNativeSeparators(path);
            }
            if (role == Qt::DisplayRole && index.column() == 0) {
                return QFileInfo(path).fileName();
            }
            return {};
        }
        const auto& group = groups_.at(static_cast<qsizetype>(index.internalId() - 1));
        const int line = group.lines.at(index.row());
        if (role == Qt::UserRole) {
            return group.path;
        }
        if (role == Qt::UserRole + 1) {
            return line;
        }
        if (role == Qt::DisplayRole) {
            return index.column() ? QString::number(line + 1) : group.labels.value(line);
        }
        return {};
    }

private:
    QList<BookmarkGroup> groups_;
};

BookmarksPanel::BookmarksPanel(QWidget* parent)
    : QWidget(parent), tree_(new QTreeView(this)), model_(new BookmarkModel(this)) {
    tree_->setModel(model_);
    EmptyHint::over(tree_, tr("Bookmarked lines appear here"));
    tree_->setUniformRowHeights(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tree_);
    activateOnReturn(tree_);
    connect(tree_, &QTreeView::activated, this, [this](const QModelIndex& index) {
        const auto line = index.data(Qt::UserRole + 1);
        if (line.isValid()) {
            emit locationActivated(index.data(Qt::UserRole).toString(), line.toInt());
        }
    });
}

BookmarksPanel::~BookmarksPanel() {
    if (cancel_) {
        cancel_->store(true);
    }
}

void BookmarksPanel::refresh(const BreakpointStore* bookmarks, const QHash<QChar, NavigationPoint>& mnemonics,
                             const QHash<QString, QString>& buffers) {
    if (cancel_) {
        cancel_->store(true);
        cancel_.reset();
    }
    model_->replace({});
    if (!bookmarks) {
        return;
    }
    const auto snapshot = bookmarks->snapshot();
    if (snapshot.lines.isEmpty()) {
        return;
    }
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    cancel_ = cancel;
    auto* watcher = new QFutureWatcher<QList<BookmarkGroup>>(this);
    BackgroundTasks::instance().watch(watcher, tr("Loading bookmarks…"), [cancel] { cancel->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel] {
        watcher->deleteLater();
        if (cancel_ == cancel && !cancel->load() && model_->replace(watcher->future().takeResult())) {
            tree_->expandAll();
        }
    });
    watcher->setFuture(QtConcurrent::run([snapshot, mnemonics, buffers, cancel] {
        return bookmarkPreviews(snapshot, mnemonics, buffers, *cancel);
    }));
}

}  // namespace je
