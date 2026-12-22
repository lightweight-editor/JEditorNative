#include "ui/ShelfPanel.h"

#include "core/GitRepository.h"
#include "core/Settings.h"
#include "ui/DiffView.h"
#include "ui/IconButton.h"
#include "ui/ItemViewKeys.h"
#include "ui/UiMetrics.h"

#include <QFutureWatcher>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

namespace je {

namespace {

// PyCharm 的「Remove successfully applied files from the shelf」，每個專案各自記住，預設開啟。
// PyCharm's "Remove successfully applied files from the shelf", remembered per project, on by default.
constexpr char kRemoveAppliedKey[] = "git/shelfRemoveApplied";
constexpr int kShelfRole = Qt::UserRole;
constexpr int kFileRole = Qt::UserRole + 1;
constexpr int kNameColumn = 0;
constexpr int kDateColumn = 1;
constexpr int kToolIcon = 16;

template <class T, class Callback>
void watch(QObject* context, QFuture<T> future, Callback callback) {
    auto* watcher = new QFutureWatcher<T>(context);
    QObject::connect(watcher, &QFutureWatcherBase::finished, context, [watcher, callback] {
        watcher->deleteLater();
        callback(watcher->future().result());
    });
    watcher->setFuture(future);
}

}  // namespace

ShelfPanel::ShelfPanel(GitRepository* repository, QWidget* parent) : QWidget(parent), repository_(repository) {
    tree_ = new QTreeWidget(this);
    tree_->setObjectName(QStringLiteral("shelfList"));
    tree_->setColumnCount(2);
    tree_->setHeaderLabels({tr("Shelf"), tr("Date")});
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(kNameColumn, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(kDateColumn, QHeaderView::ResizeToContents);
    tree_->setUniformRowHeights(true);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    activateOnReturn(tree_);
    connect(tree_, &QTreeWidget::itemActivated, this, [this] { showSelectedDiff(); });
    connect(tree_, &QTreeWidget::currentItemChanged, this, &ShelfPanel::updateButtons);
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, &ShelfPanel::showContextMenu);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(buildButtons());
    layout->addWidget(tree_, 1);
    connect(repository_, &GitRepository::rootChanged, this, [this] {
        running_ = false;
        refresh();
    });
    refresh();
}

QWidget* ShelfPanel::buildButtons() {
    // 工具列放不下時把按鈕收進溢出選單，不撐寬停駐的 Commit 視窗。
    // A tool bar folds buttons into its overflow menu instead of widening the docked Commit window.
    auto* bar = new QToolBar(this);
    bar->setToolButtonStyle(Qt::ToolButtonIconOnly);
    bar->setIconSize(QSize(scaled(kToolIcon), scaled(kToolIcon)));
    bar->setContentsMargins(toolBarMargins());
    unshelve_ = bar->addAction(icon(IconId::Undo), tr("Unshelve"), this, &ShelfPanel::unshelveSelected);
    diff_ = bar->addAction(icon(IconId::Split), tr("Show Diff"), this, &ShelfPanel::showSelectedDiff);
    rename_ = bar->addAction(icon(IconId::Edit), tr("Rename…"), this, &ShelfPanel::renameSelected);
    delete_ = bar->addAction(icon(IconId::Trash), tr("Delete…"), this, &ShelfPanel::deleteSelected);
    auto* options = new QToolButton(bar);
    options->setText(tr("Options"));
    showIconOnly(options, IconId::Settings);
    options->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(options);
    removeApplied_ = menu->addAction(tr("Remove Successfully Applied Files from the Shelf"));
    removeApplied_->setCheckable(true);
    removeApplied_->setChecked(true);
    connect(removeApplied_, &QAction::toggled, this, [this](bool on) {
        if (repository_->isValid()) {
            openSettings()->setValue(projectKey(repository_->root(), QString::fromLatin1(kRemoveAppliedKey)), on);
        }
    });
    options->setMenu(menu);
    bar->addSeparator();
    bar->addWidget(options);
    return bar;
}

QString ShelfPanel::directory() const {
    return repository_->isValid() ? shelfDirectory(configDirectory(), repository_->root()) : QString();
}

void ShelfPanel::refresh() {
    const QString folder = directory();
    if (repository_->isValid()) {
        const QSignalBlocker blocker(removeApplied_);
        removeApplied_->setChecked(
            openSettings()->value(projectKey(repository_->root(), QString::fromLatin1(kRemoveAppliedKey)), true).toBool());
    }
    const int revision = ++revision_;
    watch(this, QtConcurrent::run([folder] { return listShelves(folder); }), [this, revision](const QList<ShelfEntry>& list) {
        if (revision == revision_) {
            populate(list);
        }
    });
}

void ShelfPanel::populate(const QList<ShelfEntry>& shelves) {
    const ShelfEntry* previous = currentShelf();
    const QString selected = previous ? previous->folder : QString();
    shelves_ = shelves;
    tree_->clear();
    for (int i = 0; i < shelves_.size(); ++i) {
        const ShelfEntry& entry = shelves_.at(i);
        auto* item = new QTreeWidgetItem(tree_, {entry.name, QLocale().toString(entry.created.toLocalTime(), QLocale::ShortFormat)});
        item->setData(kNameColumn, kShelfRole, i);
        item->setToolTip(kNameColumn, tr("%n file(s)", nullptr, static_cast<int>(entry.files.size())));
        for (const QString& file : entry.files) {
            auto* child = new QTreeWidgetItem(item, {file});
            child->setData(kNameColumn, kShelfRole, i);
            child->setData(kNameColumn, kFileRole, file);
        }
        if (entry.folder == selected || (selected.isEmpty() && i == 0)) {
            tree_->setCurrentItem(item);
        }
    }
    updateButtons();
}

const ShelfEntry* ShelfPanel::currentShelf() const {
    const QTreeWidgetItem* item = tree_->currentItem();
    if (item == nullptr) {
        return nullptr;
    }
    const int index = item->data(kNameColumn, kShelfRole).toInt();
    return index >= 0 && index < shelves_.size() ? &shelves_.at(index) : nullptr;
}

QString ShelfPanel::currentFile() const {
    const QTreeWidgetItem* item = tree_->currentItem();
    return item ? item->data(kNameColumn, kFileRole).toString() : QString();
}

void ShelfPanel::updateButtons() {
    const bool chosen = currentShelf() != nullptr && !running_;
    unshelve_->setEnabled(chosen && repository_->isValid());
    diff_->setEnabled(chosen);
    rename_->setEnabled(chosen);
    delete_->setEnabled(chosen);
}

void ShelfPanel::setRunning(bool running) {
    running_ = running;
    updateButtons();
}

void ShelfPanel::showContextMenu(const QPoint& position) {
    if (currentShelf() == nullptr) {
        return;
    }
    QMenu menu(this);
    menu.addAction(unshelve_);
    menu.addAction(diff_);
    menu.addSeparator();
    menu.addAction(rename_);
    menu.addAction(delete_);
    connect(repository_, &GitRepository::rootChanged, &menu, &QMenu::close);
    menu.exec(tree_->viewport()->mapToGlobal(position));
}

void ShelfPanel::shelve(const QList<GitFileStatus>& files, const QString& suggestedName) {
    if (running_ || files.isEmpty() || !repository_->isValid()) {
        return;
    }
    const auto expected = repository_->checkpoint();
    bool accepted = false;
    const QString name = QInputDialog::getText(this, tr("Shelve Changes"), tr("Shelf name:"), QLineEdit::Normal,
                                               suggestedName, &accepted).trimmed();
    if (!accepted || name.isEmpty()) {
        return;
    }
    if (expected != repository_->checkpoint()) {
        emit message(tr("Changes have moved. Review the selection again."));
        return;
    }
    const ShelveRequest request{directory(), name, repository_->status().headOid, files};
    auto result = std::make_shared<ShelveResult>();
    setRunning(true);
    repository_->runTask(GitRepository::Lane::Write, this, [request, result](const GitContext& ctx) {
        *result = shelveChanges(ctx, request);
    }, [this, result] {
        setRunning(false);
        // 讓 Git 整合重新載入被還原的編輯器 / Lets the Git integration reload the reverted editors.
        emit repository_->commandFinished(result->ok, tr("Shelve Changes"), result->error);
        repository_->scheduleRefresh();
        refresh();
        if (result->ok) {
            emit shelved();
        } else if (!result->entry.folder.isEmpty()) {
            emit message(tr("The changes were shelved but not reverted: %1").arg(result->error));
        } else {
            emit message(result->error);
        }
    });
}

void ShelfPanel::unshelveSelected() {
    const ShelfEntry* shelf = currentShelf();
    if (shelf == nullptr || running_) {
        return;
    }
    const ShelfEntry entry = *shelf;
    // 先存檔，git apply 看到的才是編輯器裡的內容 / Save first so git apply sees what the editors show.
    if (!repository_->prepareWrite(this, saveAll_, [this, entry] { unshelveEntry(entry); })) {
        return;
    }
    unshelveEntry(entry);
}

void ShelfPanel::unshelveEntry(const ShelfEntry& entry) {
    if (running_ || !repository_->isValid()) {
        return;
    }
    const bool removeApplied = removeApplied_->isChecked();
    auto result = std::make_shared<UnshelveResult>();
    setRunning(true);
    repository_->runTask(GitRepository::Lane::Write, this, [entry, removeApplied, result](const GitContext& ctx) {
        *result = unshelveChanges(ctx, entry, removeApplied);
    }, [this, result] {
        setRunning(false);
        emit repository_->commandFinished(result->clean, tr("Unshelve"), result->output);
        repository_->scheduleRefresh();
        refresh();
        if (result->ok && !result->clean) {
            emit message(tr("Unshelved with conflicts; the shelf is kept. Resolve the conflicts in the Commit tool window."));
        }
    });
}

void ShelfPanel::showSelectedDiff() {
    const ShelfEntry* shelf = currentShelf();
    if (shelf == nullptr) {
        return;
    }
    const ShelfEntry entry = *shelf;
    const QString file = currentFile();
    watch(this, QtConcurrent::run([entry] { return readShelfPatch(entry); }),
          [this, entry, file](const std::optional<QByteArray>& patch) {
        if (!patch) {
            emit message(tr("Could not read the shelf."));
            return;
        }
        const QByteArray text = file.isEmpty() ? *patch : patchSection(*patch, file);
        showDiffWindow(window(), tr("Shelf: %1").arg(file.isEmpty() ? entry.name : file), QString::fromUtf8(text));
    });
}

void ShelfPanel::renameSelected() {
    const ShelfEntry* shelf = currentShelf();
    if (shelf == nullptr || running_) {
        return;
    }
    ShelfEntry entry = *shelf;
    bool accepted = false;
    const QString name = QInputDialog::getText(this, tr("Rename Shelf"), tr("Shelf name:"), QLineEdit::Normal,
                                               entry.name, &accepted).trimmed();
    if (!accepted || name.isEmpty() || name == entry.name) {
        return;
    }
    entry.name = name;
    watch(this, QtConcurrent::run([entry] { return writeShelfMetadata(entry); }), [this](bool ok) {
        if (!ok) {
            emit message(tr("Could not rename the shelf."));
        }
        refresh();
    });
}

void ShelfPanel::deleteSelected() {
    const ShelfEntry* shelf = currentShelf();
    if (shelf == nullptr || running_) {
        return;
    }
    const ShelfEntry entry = *shelf;
    if (QMessageBox::question(this, tr("Delete Shelf"), tr("Delete the shelf \"%1\"? Its changes are lost.").arg(entry.name),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    watch(this, QtConcurrent::run([entry] { return je::deleteShelf(entry); }), [this](bool ok) {
        if (!ok) {
            emit message(tr("Could not delete the shelf."));
        }
        refresh();
    });
}

}  // namespace je
