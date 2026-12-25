#include "ui/ConflictsDialog.h"

#include "core/AgentHandoff.h"
#include "core/GitRepository.h"
#include "ui/MergeDialog.h"
#include "ui/UiMetrics.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPointer>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <memory>

namespace je {

namespace {

constexpr int kWindowWidth = 640;
constexpr int kWindowHeight = 360;
constexpr int kPathRole = Qt::UserRole;
constexpr int kMergeableRole = Qt::UserRole + 1;

QString changeText(ConflictChange change) {
    switch (change) {
    case ConflictChange::Added:
        return ConflictsDialog::tr("Added");
    case ConflictChange::Deleted:
        return ConflictsDialog::tr("Deleted");
    case ConflictChange::Modified:
        break;
    }
    return ConflictsDialog::tr("Modified");
}

}  // namespace

bool resolveConflictFiles(GitRepository* repository, QObject* context, const ConflictSaveAll& saveAll,
                          const QStringList& paths, ConflictSide side, std::function<void(const QString& error)> done) {
    if (paths.isEmpty()) {
        return false;
    }
    // 先存檔：編輯器裡還沒存的修改不能被 checkout 蓋掉而不自知
    // Save first, so a checkout never silently overwrites edits that only live in an editor.
    if (!repository->prepareWrite(context, saveAll, [repository, context, saveAll, paths, side, done] {
            resolveConflictFiles(repository, context, saveAll, paths, side, done);
        })) {
        return false;
    }
    const QString title = side == ConflictSide::Yours ? ConflictsDialog::tr("Accept Yours") : ConflictsDialog::tr("Accept Theirs");
    auto error = std::make_shared<QString>();
    // 以倉庫為 context：對話框關掉後仍要回報結果並重新讀狀態
    // The repository is the context, so the result is still reported and the status re-read after the dialog closes.
    repository->runTask(GitRepository::Lane::Write, repository,
                        [paths, side, error](const GitContext& ctx) { *error = resolveConflicts(ctx, paths, side); },
                        [repository, title, error, guard = QPointer<QObject>(context), done] {
                            emit repository->commandFinished(error->isEmpty(), title, *error);
                            repository->scheduleRefresh();
                            if (guard && done) {
                                done(*error);
                            }
                        });
    return true;
}

ConflictsDialog::ConflictsDialog(QWidget* parent, GitRepository* repository, ConflictSaveAll saveAll)
    : QDialog(parent),
      repository_(repository),
      saveAll_(std::move(saveAll)),
      files_(new QTreeWidget(this)),
      yours_(new QPushButton(tr("Accept Yours"), this)),
      theirs_(new QPushButton(tr("Accept Theirs"), this)),
      merge_(new QPushButton(tr("Merge…"), this)),
      send_(new QPushButton(tr("Send to Agent"), this)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName("conflictsDialog");
    setWindowTitle(tr("Conflicts"));
    resize(scaled(kWindowWidth), scaled(kWindowHeight));
    files_->setObjectName("conflictFiles");
    files_->setHeaderLabels({tr("Name"), tr("Yours"), tr("Theirs")});
    files_->setRootIsDecorated(false);
    files_->setUniformRowHeights(true);
    files_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    files_->header()->setStretchLastSection(false);
    files_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    files_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    files_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    yours_->setObjectName("acceptYours");
    theirs_->setObjectName("acceptTheirs");
    merge_->setObjectName("mergeConflict");
    send_->setObjectName("sendConflicts");
    send_->setToolTip(tr("Puts these files and where both sides come from into an agent's input"));
    auto* buttons = new QVBoxLayout;
    for (QPushButton* button : {yours_, theirs_, merge_, send_}) {
        button->setAutoDefault(false);
        buttons->addWidget(button);
    }
    buttons->addStretch(1);
    auto* body = new QHBoxLayout;
    body->addWidget(files_, 1);
    body->addLayout(buttons);
    auto* close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(body, 1);
    layout->addWidget(close);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(yours_, &QPushButton::clicked, this, [this] { acceptSide(ConflictSide::Yours); });
    connect(theirs_, &QPushButton::clicked, this, [this] { acceptSide(ConflictSide::Theirs); });
    connect(merge_, &QPushButton::clicked, this, &ConflictsDialog::mergeCurrent);
    connect(send_, &QPushButton::clicked, this, &ConflictsDialog::sendToAgent);
    connect(files_, &QTreeWidget::itemDoubleClicked, this, &ConflictsDialog::mergeCurrent);
    connect(files_, &QTreeWidget::itemSelectionChanged, this, &ConflictsDialog::updateButtons);
    connect(repository_, &GitRepository::statusChanged, this, &ConflictsDialog::refresh);
    connect(repository_, &GitRepository::rootChanged, this, &QDialog::reject);
    refresh();
}

ConflictsDialog* ConflictsDialog::showFor(QWidget* window, GitRepository* repository, const ConflictSaveAll& saveAll) {
    const auto open = window->findChildren<ConflictsDialog*>(Qt::FindDirectChildrenOnly);
    if (!open.isEmpty()) {
        open.first()->raise();
        open.first()->activateWindow();
        return open.first();
    }
    auto* dialog = new ConflictsDialog(window, repository, saveAll);
    dialog->show();
    return dialog;
}

ConflictsDialog* ConflictsDialog::resolveFile(QWidget* window, GitRepository* repository, const ConflictSaveAll& saveAll,
                                              const QString& relativePath) {
    for (const GitFileStatus& file : repository->status().files) {
        if (file.conflicted && file.path == relativePath && canMergeConflict(conflictSides(file.index, file.worktree))) {
            MergeDialog::showFor(window, repository, relativePath, saveAll);
            return nullptr;
        }
    }
    return showFor(window, repository, saveAll);
}

void ConflictsDialog::refresh() {
    if (!repository_->hasStatus()) {
        return;
    }
    const QStringList selected = selectedPaths();
    files_->clear();
    for (const GitFileStatus& file : repository_->status().files) {
        if (!file.conflicted) {
            continue;
        }
        const ConflictSides sides = conflictSides(file.index, file.worktree);
        auto* item = new QTreeWidgetItem(files_, {file.path, changeText(sides.yours), changeText(sides.theirs)});
        item->setData(0, kPathRole, file.path);
        item->setData(0, kMergeableRole, canMergeConflict(sides));
        item->setToolTip(0, file.path);
        item->setSelected(selected.contains(file.path));
    }
    // 全部解決後自動關閉，和 PyCharm 一樣 / Close once everything is resolved, as PyCharm does.
    if (files_->topLevelItemCount() == 0 && sawConflicts_) {
        close();
        return;
    }
    sawConflicts_ = sawConflicts_ || files_->topLevelItemCount() > 0;
    if (files_->selectedItems().isEmpty() && files_->topLevelItemCount() > 0) {
        files_->setCurrentItem(files_->topLevelItem(0));
    }
    // 每次重新讀取狀態後才允許下一個操作 / Allow the next action only after the status was re-read.
    busy_ = false;
    updateButtons();
}

QStringList ConflictsDialog::selectedPaths() const {
    QStringList paths;
    for (const QTreeWidgetItem* item : files_->selectedItems()) {
        paths.append(item->data(0, kPathRole).toString());
    }
    return paths;
}

void ConflictsDialog::updateButtons() {
    const QList<QTreeWidgetItem*> items = files_->selectedItems();
    const bool ready = !busy_ && !items.isEmpty();
    yours_->setEnabled(ready);
    theirs_->setEnabled(ready);
    send_->setEnabled(!busy_ && files_->topLevelItemCount() > 0);
    merge_->setEnabled(ready && items.size() == 1 && items.first()->data(0, kMergeableRole).toBool());
}

void ConflictsDialog::acceptSide(ConflictSide side) {
    const QStringList paths = selectedPaths();
    if (busy_ || paths.isEmpty()) {
        return;
    }
    // 要等存檔時稍後才會開始，這段期間不鎖住按鈕 / When saving defers the work, the buttons stay enabled meanwhile.
    busy_ = resolveConflictFiles(repository_, this, saveAll_, paths, side);
    updateButtons();
}

void ConflictsDialog::sendToAgent() {
    send_->setEnabled(false);
    auto origin = std::make_shared<ConflictOrigin>();
    repository_->runTask(GitRepository::Lane::Read, this, [origin](const GitContext& context) { *origin = readConflictOrigin(context); }, [this, origin] {
        const QString text = conflictsText(repository_->status().files, *origin);
        if (text.isEmpty()) {
            updateButtons();
            return;
        }
        // 終端機在這個視窗後面，留著會擋住 / The terminal is behind this window, which would be in the way.
        close();
        emit sendRequested(text);
    });
}

void ConflictsDialog::mergeCurrent() {
    const QList<QTreeWidgetItem*> items = files_->selectedItems();
    if (busy_ || items.size() != 1 || !items.first()->data(0, kMergeableRole).toBool()) {
        return;
    }
    // 合併視窗掛在主視窗下，這個清單自動關閉時它仍留著 / The merge window belongs to the main window, so it
    // stays when this list closes itself.
    QWidget* owner = parentWidget() != nullptr ? parentWidget() : this;
    MergeDialog::showFor(owner, repository_, items.first()->data(0, kPathRole).toString(), saveAll_);
}

}  // namespace je
