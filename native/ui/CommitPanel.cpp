#include "ui/CommitPanel.h"
#include "ui/AdaptiveStyle.h"
#include "ui/EmptyHint.h"
#include "ui/Icons.h"
#include "ui/ItemViewKeys.h"

#include "core/AgentHandoff.h"
#include "core/GitRepository.h"
#include "core/Settings.h"
#include "ui/ChangeTreeModel.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QFile>
#include <QComboBox>
#include <QDir>
#include <QLineEdit>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QShortcut>
#include <QSplitter>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr char kMessageHistoryKey[] = "git/commitMessages";
constexpr int kMessageHistoryLimit = 20;
constexpr int kMessageMenuWidth = 80;

constexpr int kMessageStretch = 1;
constexpr int kTreeStretch = 3;
constexpr int kCommitRowSpacing = 4;
// 超過這個大小的 .gitignore 不改寫，避免讀入意外的巨大檔案 / A .gitignore larger than this is left alone.
constexpr qint64 kMaxGitignoreBytes = 2 * 1024 * 1024;

QByteArray nulJoined(const QStringList& paths) {
    QByteArray bytes;
    for (const QString& path : paths) {
        bytes.append(path.toUtf8()).append('\0');
    }
    return bytes;
}

QStringList pathsOf(const QList<GitFileStatus>& files) {
    QStringList paths;
    for (const GitFileStatus& file : files) {
        if (!file.originalPath.isEmpty()) {
            paths.append(file.originalPath);
        }
        paths.append(file.path);
    }
    return paths;
}

QString rollbackFiles(const GitContext& ctx, const QList<GitFileStatus>& files, GitRepository::Checkpoint checkpoint) {
    const auto current = readGitSnapshot(ctx);
    const auto stale = QCoreApplication::translate("CommitPanel", "Changes have moved. Review the selection again.");
    if (!current.error.isEmpty() || current.status.headOid != checkpoint.head ||
        current.status.branch != checkpoint.branch || current.operation != checkpoint.operation) {
        return stale;
    }
    QHash<QString, GitFileStatus> live;
    for (const auto& file : current.status.files) {
        live.insert(file.path, file);
    }
    QList<GitFileStatus> restore;
    QList<GitFileStatus> unstage;
    QStringList trash;
    for (const auto& file : files) {
        const auto found = live.value(file.path);
        if (found.path != file.path || found.originalPath != file.originalPath || found.untracked != file.untracked ||
            found.index != file.index || found.worktree != file.worktree || file.conflicted || file.path.endsWith(u'/')) {
            return stale;
        }
        if (file.untracked) {
            trash.append(file.path);
        } else {
            (file.isAdded() ? unstage : restore).append(file);
        }
    }
    for (const auto* group : {&restore, &unstage}) {
        if (group->isEmpty()) {
            continue;
        }
        QStringList args{"--literal-pathspecs", "restore", "--staged", "--pathspec-from-file=-", "--pathspec-file-nul"};
        if (group == &restore) {
            args << "--source=HEAD" << "--worktree";
        }
        const auto result = runGitWorker(ctx, args, nulJoined(pathsOf(*group)));
        if (!result.ok) {
            return result.error;
        }
    }
    // restore 只改索引，submodule 的資料夾要另外簽出記錄的提交；裡面有會被蓋掉的修改時 git 會拒絕
    // restore only changes the index, so a submodule's folder is checked out to the recorded commit separately; git
    // refuses when that would overwrite changes inside it.
    QStringList submodules;
    for (const auto& file : restore) {
        if (file.submodule) {
            submodules.append(file.path);
        }
    }
    if (!submodules.isEmpty()) {
        const auto result = runGitWorker(ctx, QStringList{"submodule", "update", "--"} + submodules);
        if (!result.ok) {
            return result.error;
        }
    }
    for (const auto& path : trash) {
        if (ctx.cancelled->load() || !QFile::moveToTrash(QDir(ctx.root).filePath(path))) {
            return QCoreApplication::translate("CommitPanel", "Could not move to the recycle bin:\n%1").arg(path);
        }
    }
    return {};
}

// 進行中的操作對應的 git 子命令 / The git subcommand of an operation in progress.
QString operationCommand(GitOperation operation) {
    switch (operation) {
    case GitOperation::Rebase:
        return QStringLiteral("rebase");
    case GitOperation::Merge:
        return QStringLiteral("merge");
    case GitOperation::CherryPick:
        return QStringLiteral("cherry-pick");
    case GitOperation::Revert:
        return QStringLiteral("revert");
    case GitOperation::None:
        break;
    }
    return {};
}

}  // namespace

CommitPanel::CommitPanel(GitRepository* repository, QWidget* parent) : QWidget(parent), repository_(repository) {
    buildUi();
    connect(repository_, &GitRepository::rootChanged, this, &CommitPanel::resetProject);
    connect(repository_, &GitRepository::statusChanged, this, &CommitPanel::rebuild);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this] { tree_->viewport()->update(); });
    rebuild();
}

void CommitPanel::buildUi() {
    tree_ = new QTreeView(this);
    tree_->setObjectName("commitChanges");
    model_ = new ChangeTreeModel(tree_);
    tree_->setModel(model_);
    EmptyHint::over(tree_, tr("No changes to commit"));
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    tree_->header()->setStretchLastSection(true);
    tree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tree_->header()->setResizeContentsPrecision(100);
    activateOnReturn(tree_);
    connect(tree_, &QTreeView::activated, this, &CommitPanel::onActivated);
    connect(tree_, &QTreeView::customContextMenuRequested, this, &CommitPanel::showContextMenu);
    connect(model_, &ChangeTreeModel::dataChanged, this, [this] {
        checksChanged_ = rebuilding_;
    });

    message_ = new QPlainTextEdit(this);
    message_->setObjectName("commitMessage");
    message_->setPlaceholderText(tr("Commit Message"));
    AdaptiveStyle::setFramed(message_);
    // PyCharm：Ctrl+M 列出之前的提交訊息 / PyCharm: Ctrl+M lists earlier commit messages.
    auto* historyShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_M), message_);
    historyShortcut->setContext(Qt::WidgetShortcut);
    connect(historyShortcut, &QShortcut::activated, this, &CommitPanel::showMessageHistory);
    auto* amendShortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_M), this);
    amendShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(amendShortcut, &QShortcut::activated, this, &CommitPanel::toggleAmend);
    auto* commitShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), message_);
    commitShortcut->setContext(Qt::WidgetShortcut);
    connect(commitShortcut, &QShortcut::activated, this, [this] { commit(false); });

    auto* splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(tree_);
    splitter->addWidget(message_);
    splitter->setStretchFactor(0, kTreeStretch);
    splitter->setStretchFactor(1, kMessageStretch);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(toolBarMargins());
    layout->setSpacing(toolBarSpacing());
    layout->addWidget(buildOperationBar());
    layout->addWidget(buildListBar());
    tree_->installEventFilter(this);
    list_->installEventFilter(this);
    filter_->installEventFilter(this);
    message_->installEventFilter(this);
    layout->addWidget(splitter, 1);
    layout->addWidget(buildCommitRow());
    for (QWidget* control : QList<QWidget*>{listActions_, options_, amend_, commitButton_, commitOptions_}) {
        control->installEventFilter(this);
    }
}

QWidget* CommitPanel::buildOperationBar() {
    operationBar_ = new QWidget(this);
    operationLabel_ = new QLabel(operationBar_);
    operationLabel_->setWordWrap(true);
    resolveButton_ = new QPushButton(tr("Resolve…"), operationBar_);
    resolveButton_->setObjectName("resolveConflicts");
    continueButton_ = new QPushButton(tr("Continue"), operationBar_);
    skipButton_ = new QPushButton(tr("Skip"), operationBar_);
    skipButton_->setObjectName("skipOperation");
    abortButton_ = new QPushButton(tr("Abort"), operationBar_);
    connect(resolveButton_, &QPushButton::clicked, this, [this] { emit resolveRequested({}); });
    connect(continueButton_, &QPushButton::clicked, this, [this] { finishOperation(false); });
    connect(skipButton_, &QPushButton::clicked, this, [this] {
        const QString command = operationCommand(repository_->operation());
        if (!command.isEmpty() &&
            QMessageBox::question(this, tr("Skip"), tr("Skip the current commit? Its changes are left out.")) == QMessageBox::Yes) {
            repository_->runCommand(tr("Skip"), {command, QStringLiteral("--skip")});
        }
    });
    connect(abortButton_, &QPushButton::clicked, this, [this] { finishOperation(true); });
    auto* layout = new QHBoxLayout(operationBar_);
    layout->addWidget(operationLabel_, 1);
    layout->addWidget(resolveButton_);
    layout->addWidget(continueButton_);
    layout->addWidget(skipButton_);
    layout->addWidget(abortButton_);
    operationBar_->hide();
    return operationBar_;
}

QWidget* CommitPanel::buildCommitRow() {
    auto* row = new QWidget(this);
    amend_ = new QCheckBox(tr("Amend"), row);
    commitButton_ = new QPushButton(tr("Commit"), row);
    commitOptions_ = new QToolButton(row);
    commitOptions_->setArrowType(Qt::DownArrow);
    commitOptions_->setAccessibleName(tr("Commit and Push…"));
    commitOptions_->setToolTip(tr("Commit and Push…"));
    commitOptions_->setPopupMode(QToolButton::InstantPopup);
    auto* options = new QMenu(commitOptions_);
    options->addAction(tr("Commit and Push…"), this, [this] { commit(true); });
    options->addAction(tr("Shelve Changes…"), this, &CommitPanel::shelveSelection);
    commitOptions_->setMenu(options);
    commitButton_->setObjectName("commitButton");
    commitButton_->setDefault(true);
    connect(commitButton_, &QPushButton::clicked, this, [this] { commit(false); });
    auto* refresh = new QToolButton(row);
    refresh->setIcon(icon(IconId::Refresh));
    refresh->setAutoRaise(true);
    refresh->setAccessibleName(tr("Refresh"));
    refresh->setToolTip(tr("Refresh"));
    connect(refresh, &QToolButton::clicked, repository_, &GitRepository::scheduleRefresh);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(scaled(kCommitRowSpacing));
    layout->addWidget(amend_);
    layout->addWidget(refresh);
    layout->addStretch(1);
    layout->addWidget(commitButton_);
    layout->addWidget(commitOptions_);
    return row;
}

void CommitPanel::focusMessage() {
    repository_->scheduleRefresh();
    message_->setFocus();
}

void CommitPanel::updateOperationBar() {
    const QString command = operationCommand(repository_->operation());
    // stash pop 的衝突沒有進行中的操作，仍要提供 Resolve… / A stash pop conflict has no operation in progress but still needs Resolve….
    const auto& files = repository_->status().files;
    const int conflicts = static_cast<int>(std::count_if(files.cbegin(), files.cend(), [](const GitFileStatus& file) {
        return file.conflicted;
    }));
    operationBar_->setVisible(!command.isEmpty() || conflicts > 0);
    resolveButton_->setVisible(conflicts > 0);
    continueButton_->setVisible(!command.isEmpty());
    // 合併沒有 --skip / A merge has no --skip.
    skipButton_->setVisible(!command.isEmpty() && repository_->operation() != GitOperation::Merge);
    abortButton_->setVisible(!command.isEmpty());
    if (!command.isEmpty()) {
        operationLabel_->setText(tr("A %1 is in progress. Resolve the conflicts, add the files, then continue.").arg(command));
    } else if (conflicts > 0) {
        operationLabel_->setText(tr("%n file(s) have merge conflicts.", nullptr, conflicts));
    }
}

void CommitPanel::onActivated(const QModelIndex& index) {
    const auto file = model_->file(index);
    if (file.path.isEmpty()) {
        return;
    }
    if (file.conflicted) {
        // 和 PyCharm 一樣，衝突檔案開啟合併而不是差異 / As in PyCharm, a conflicted file opens the merge, not the diff.
        emit resolveRequested(file.path);
        return;
    }
    const auto path = repository_->absolutePath(file.path);
    if (file.untracked) {
        emit openFileRequested(path);
    } else {
        emit diffRequested(path);
    }
}

QList<GitSelection> CommitPanel::selections(bool checkedOnly) const {
    return model_->selection(checkedOnly ? QModelIndexList{} : tree_->selectionModel()->selectedRows(), checkedOnly);
}

QList<GitFileStatus> CommitPanel::selectedEntries() const {
    return model_->entries(tree_->selectionModel()->selectedRows());
}

void CommitPanel::showContextMenu(const QPoint& position) {
    const auto selected = selectedEntries();
    if (!canOperate() || selected.isEmpty()) {
        return;
    }
    QMenu menu(this);
    const auto conflicted = std::find_if(selected.cbegin(), selected.cend(), [](const GitFileStatus& file) { return file.conflicted; });
    if (conflicted != selected.cend()) {
        const QString path = selected.size() == 1 ? conflicted->path : QString();
        menu.addAction(tr("Resolve Conflicts…"), this, [this, path] { emit resolveRequested(path); });
        menu.addSeparator();
    }
    menu.addAction(tr("Show Diff"), this, [this] { onActivated(tree_->currentIndex()); });
    menu.addAction(tr("Jump to Source"), this, [this, selected] {
        emit openFileRequested(repository_->absolutePath(selected.first().path));
    });
    menu.addSeparator();
    menu.addAction(tr("Move to Another Changelist…") + QStringLiteral("\tAlt+Shift+M"), this, [this] { moveSelection(); });
    if (selected.size() == 1 && !selected.first().untracked) {
        const auto& path = selected.first().path;
        menu.addAction(tr("Move Lines to Another Changelist…"), this, [this, path] { moveChangedLines(path); });
        if (!lists_.file(path).hunks.isEmpty()) {
            menu.addAction(tr("Move Entire File…"), this, [this] { moveSelection(true); });
        }
    }
    menu.addSeparator();
    menu.addAction(tr("Rollback…"), this, [this, selected] { rollback(selected); });
    menu.addAction(tr("Shelve Changes…"), this, &CommitPanel::shelveSelection);
    menu.addAction(tr("Add to VCS"), this, [this, selected] { addToVcs(selected); });
    menu.addAction(tr("Add to .gitignore"), this, [this, selected] { addToGitignore(selected); });
    connect(repository_, &GitRepository::rootChanged, &menu, &QMenu::close);
    menu.exec(tree_->viewport()->mapToGlobal(position));
}

GitCommitRequest CommitPanel::request(bool stageOnly) const {
    const auto& status = repository_->status();
    return {status.headOid, status.branch, selections(!stageOnly), message_->toPlainText().trimmed(),
            amend_->isChecked(), signOff_->isChecked(), stageOnly};
}

void CommitPanel::commit(bool push, bool stageOnly) {
    if (!canOperate() || repository_->operation() != GitOperation::None) {
        return;
    }
    const auto pending = request(stageOnly);
    if (!stageOnly && pending.message.isEmpty()) {
        emit message(tr("Enter a commit message"));
        message_->setFocus();
        return;
    }
    if (pending.files.isEmpty() && (stageOnly || !pending.amend)) {
        emit message(tr("Select the files to commit"));
        return;
    }
    if (!repository_->prepareWrite(this, saveAll_, [this, push, pending, list = visibleList()] {
            const auto resume = [this, push, pending, list] {
                if (list != visibleList() || pending != request(pending.stageOnly)) {
                    emit message(tr("Selection changed while saving. Review and retry."));
                    return;
                }
                commit(push, pending.stageOnly);
            };
            if (rebuilding_) {
                afterRebuild_ = resume;
            } else {
                resume();
            }
        })) {
        return;
    }
    submit(pending, push);
}

void CommitPanel::stageFile(const QString& relativePath) {
    if (rebuilding_ && !running_ && repository_->hasStatus()) {
        afterRebuild_ = [this, relativePath, expected = repository_->checkpoint()] {
            if (expected == repository_->checkpoint()) {
                stageFile(relativePath);
            }
        };
        return;
    }
    if (!canOperate() || relativePath.isEmpty()) {
        return;
    }
    if (!lists_.file(relativePath).hunks.isEmpty()) {
        emit message(tr("This file spans changelists. Select changes in the Commit panel."));
        return;
    }
    if (repository_->operation() != GitOperation::None) {
        repository_->runCommand(tr("Add to VCS"), {"--literal-pathspecs", "add", "--", relativePath});
        return;
    }
    GitCommitRequest pending;
    pending.head = repository_->status().headOid;
    pending.branch = repository_->status().branch;
    pending.stageOnly = true;
    pending.files.append(GitSelection{relativePath, {}, {}});
    submit(pending, false);
}

void CommitPanel::submit(const GitCommitRequest& pending, bool push) {
    running_ = true;
    afterRebuild_ = {};
    updateControls();
    auto result = std::make_shared<GitCommitResult>();
    repository_->runTask(GitRepository::Lane::Write, this, [pending, result](const GitContext& ctx) {
        *result = applyGitSelection(ctx, pending);
    }, [this, push, pending, result] { completed(pending, *result, push); });
}

void CommitPanel::completed(const GitCommitRequest& pending, const GitCommitResult& result, bool push) {
    running_ = false;
    const auto title = pending.stageOnly ? tr("Add to VCS") : tr("Commit");
    if (!result.output.isEmpty()) {
        emit repository_->log(result.output);
    }
    if (result.rejected) {
        emit rejected(result.output, failedCommitText(pending, result.output));
    } else {
        emit repository_->commandFinished(result.ok, title, result.output);
    }
    repository_->scheduleRefresh();
    if (!result.ok) {
        rebuilding_ = result.committed;
        emit message(result.output);
        updateControls();
        return;
    }
    if (result.committed) {
        QHash<QString, QSet<int>> committed;
        for (const auto& item : pending.files) {
            if (!item.hunks.isEmpty()) {
                committed.insert(item.path, item.hunks);
            }
        }
        bool changed = false;
        for (const auto& patch : result.remaining) {
            changed |= lists_.afterCommit(patch, committed.value(patch.path));
        }
        if (changed) {
            saveLists();
        }
        rememberMessage(pending.message);
        if (pending.message == message_->toPlainText().trimmed()) {
            message_->clear();
        }
        amend_->setChecked(false);
        emit message(tr("Committed"));
        if (push) {
            emit pushRequested();
        }
    }
    // 等最新狀態回來才允許再次送出相同的勾選。
    // Keep submission disabled until the refreshed status replaces the previous selection.
    rebuilding_ = true;
    updateControls();
}

void CommitPanel::rememberMessage(const QString& text) {
    if (text.isEmpty()) {
        return;
    }
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(QLatin1StringView(kMessageHistoryKey),
                       pushRecent(settings->value(QLatin1StringView(kMessageHistoryKey)).toStringList(), text, kMessageHistoryLimit));
}

void CommitPanel::showMessageHistory() {
    const QStringList history = openSettings()->value(QLatin1StringView(kMessageHistoryKey)).toStringList();
    if (history.isEmpty()) {
        emit message(tr("No earlier commit messages"));
        return;
    }
    QMenu menu(this);
    for (const QString& text : history) {
        QString title = text.section(u'\n', 0, 0);
        if (title.size() > kMessageMenuWidth) {
            title = title.left(kMessageMenuWidth) + QStringLiteral("…");
        }
        menu.addAction(title, this, [this, text] { message_->setPlainText(text); });
    }
    menu.exec(message_->mapToGlobal(message_->cursorRect().bottomLeft()));
}

void CommitPanel::toggleAmend() {
    if (amend_->isEnabled()) {
        amend_->setChecked(!amend_->isChecked());
    }
}

void CommitPanel::rollback(const QList<GitFileStatus>& files) {
    if (files.isEmpty() || !canOperate()) {
        return;
    }
    for (const auto& file : files) {
        if (!lists_.file(file.path).hunks.isEmpty()) {
            emit message(tr("This file spans changelists. Use Rollback Lines in the editor."));
            return;
        }
    }
    const auto checkpoint = repository_->checkpoint();
    const auto answer = QMessageBox::question(this, tr("Rollback"),
        tr("Roll back the changes in %n file(s)? Local changes are lost; unversioned files go to the recycle bin.", nullptr,
           static_cast<int>(files.size())), QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes || checkpoint != repository_->checkpoint()) {
        return;
    }
    auto error = std::make_shared<QString>();
    repository_->runTask(GitRepository::Lane::Write, this, [files, checkpoint, error](const GitContext& ctx) {
        *error = rollbackFiles(ctx, files, checkpoint);
    }, [this, error] {
        if (!error->isEmpty()) {
            emit message(*error);
        }
        repository_->scheduleRefresh();
    });
}

void CommitPanel::shelveSelection() {
    const auto chosen = tree_->selectionModel()->selectedRows().isEmpty() ? selections(true) : selections(false);
    QStringList paths;
    for (const auto& item : chosen) {
        paths.append(item.path);
    }
    shelvePaths(paths);
}

// 以路徑記住選擇：存檔後樹會重建，選取可能不見了 / Remember the choice by path: saving rebuilds the tree.
void CommitPanel::shelvePaths(const QStringList& paths) {
    if (!canOperate()) {
        emit message(tr("The changes are still loading. Try again in a moment."));
        return;
    }
    QList<GitFileStatus> files;
    int unversioned = 0;
    for (const auto& file : repository_->status().files) {
        if (!paths.contains(file.path)) {
            continue;
        }
        if (file.conflicted) {
            emit message(tr("Resolve the merge conflicts before shelving."));
            return;
        }
        if (!lists_.file(file.path).hunks.isEmpty()) {
            emit message(tr("This file spans changelists. Move all of its changes to one changelist before shelving."));
            return;
        }
        if (file.untracked) {
            ++unversioned;
        } else {
            files.append(file);
        }
    }
    if (files.isEmpty()) {
        emit message(unversioned > 0 ? tr("Unversioned files cannot be shelved. Add them to Git first.")
                                     : tr("Select the changes to shelve"));
        return;
    }
    if (!repository_->prepareWrite(this, saveAll_, [this, paths] {
            if (rebuilding_) {
                afterRebuild_ = [this, paths] { shelvePaths(paths); };
            } else {
                shelvePaths(paths);
            }
        })) {
        return;
    }
    // PyCharm 以提交訊息或清單名稱當預設名稱 / PyCharm names a shelf after the commit message or the changelist.
    const QString draft = message_->toPlainText().trimmed().section(u'\n', 0, 0);
    emit shelveRequested(files, draft.isEmpty() ? visibleList() : draft);
}

void CommitPanel::addToVcs(const QList<GitFileStatus>& files) {
    if (files.isEmpty() || !canOperate()) {
        return;
    }
    if (repository_->operation() == GitOperation::None) {
        commit(false, true);
        return;
    }
    for (const auto& file : files) {
        if (!lists_.file(file.path).hunks.isEmpty()) {
            emit message(tr("Finish the current Git operation before staging individual changes."));
            return;
        }
    }
    repository_->runCommand(tr("Add to VCS"), {"--literal-pathspecs", "add", "--pathspec-from-file=-", "--pathspec-file-nul"},
                            nulJoined(pathsOf(files)));
}

void CommitPanel::addToGitignore(const QList<GitFileStatus>& files) {
    auto error = std::make_shared<QString>();
    repository_->runTask(GitRepository::Lane::Write, this, [files, error](const GitContext& ctx) {
        const auto path = QDir(ctx.root).filePath(QStringLiteral(".gitignore"));
        QFile existing(path);
        if (existing.exists() && !existing.open(QIODevice::ReadOnly)) {
            *error = tr("Could not write %1: %2").arg(path, existing.errorString());
            return;
        }
        QByteArray content = existing.isOpen() ? existing.read(kMaxGitignoreBytes) : QByteArray();
        if (existing.isOpen() && (!existing.atEnd() || existing.error() != QFile::NoError)) {
            *error = tr("Cannot read the entire .gitignore file.");
            return;
        }
        existing.close();
        if (!content.isEmpty() && !content.endsWith('\n')) {
            content.append('\n');
        }
        for (const auto& entry : files) {
            auto escaped = entry.path.toUtf8();
            escaped.replace("\\", "\\\\").replace("*", "\\*").replace("?", "\\?").replace("[", "\\[");
            content.append('/').append(escaped).append('\n');
        }
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size() || !file.commit()) {
            *error = tr("Could not write %1: %2").arg(path, file.errorString());
        }
    }, [this, error] {
        if (!error->isEmpty()) {
            emit message(*error);
        }
        repository_->scheduleRefresh();
    });
}

void CommitPanel::finishOperation(bool abort) {
    const QString command = operationCommand(repository_->operation());
    if (command.isEmpty()) {
        return;
    }
    if (abort && QMessageBox::question(this, tr("Abort"), tr("Abort the %1 and return to where it started?").arg(command))
                     != QMessageBox::Yes) {
        return;
    }
    repository_->runCommand(abort ? tr("Abort") : tr("Continue"),
                            {command, abort ? QStringLiteral("--abort") : QStringLiteral("--continue")});
}

}  // namespace je
