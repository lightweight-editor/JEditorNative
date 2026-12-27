#include "ui/GitIntegration.h"

#include "core/GitRemotes.h"
#include "core/GitRepository.h"
#include "core/GitPatch.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/CommitPanel.h"
#include "ui/ConflictsDialog.h"
#include "ui/DiffView.h"
#include "ui/EditorGit.h"
#include "ui/GitExtras.h"
#include "ui/GitRebaseFlow.h"
#include "ui/GitWorktreeDialogs.h"
#include "ui/NotificationCenter.h"
#include "ui/QuickOpenDialog.h"
#include "ui/ShelfPanel.h"
#include "ui/ToolDock.h"

#include <QAction>
#include <QCursor>
#include <QDockWidget>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QInputDialog>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPointer>
#include <QStringDecoder>
#include <QScrollBar>
#include <QShortcut>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QToolButton>

#include <algorithm>

namespace je {

namespace {

constexpr int kShortOidLength = 8;

enum class BranchEntry { New, Local, Remote };

// 重新讀檔但留在原來的位置，也不搶走焦點（被重新載入的可能是背景分頁）
// Reload the file but stay where the user was, without taking focus (it may be a background tab).
void reloadKeepingPosition(CodeEditor* editor) {
    // reloadFromDisk 以一般編輯換掉內容：游標所在行、捲動位置與復原紀錄都留著
    // reloadFromDisk swaps the content in as an ordinary edit: the caret's line, the scroll position
    // and the undo history all stay.
    const int scroll = editor->verticalScrollBar()->value();
    editor->reloadFromDisk(nullptr);
    editor->verticalScrollBar()->setValue(scroll);
}

}  // namespace

GitIntegration::GitIntegration(QMainWindow* window, QDockWidget* tabifyWith, Hooks hooks)
    : QObject(window),
      window_(window),
      hooks_(std::move(hooks)),
      repository_(new GitRepository(this)),
      branchButton_(new QToolButton(window)) {
    createDock(tabifyWith);
    extras_ = new GitExtras(window, repository_, hooks_.currentEditor, hooks_.saveAll, hooks_.openProject);
    connect(extras_, &GitExtras::log, this, &GitIntegration::log);
    connect(extras_, &GitExtras::message, this, &GitIntegration::message);
    rebase_ = new GitRebaseFlow(window, repository_, hooks_.saveAll);
    connect(rebase_, &GitRebaseFlow::message, this, &GitIntegration::message);
    // 變基停下時打開 Commit 工具視窗（Continue／Skip／Abort）；有衝突時等狀態更新後再開衝突清單
    // When a rebase stops, show the Commit tool window (Continue/Skip/Abort); with conflicts, open the conflict list
    // once the status has been re-read.
    connect(rebase_, &GitRebaseFlow::stopped, this, [this](bool conflicts) {
        showCommitPanel();
        if (conflicts) {
            showConflictsAfterRefresh();
        }
    });
    branchButton_->setAutoRaise(true);
    branchButton_->setToolTip(tr("Git branches (Ctrl+Shift+`)"));
    branchButton_->hide();
    connect(branchButton_, &QToolButton::clicked, this, &GitIntegration::showBranches);
    connect(repository_, &GitRepository::statusChanged, this, &GitIntegration::updateBranchButton);
    connect(repository_, &GitRepository::log, this, &GitIntegration::log);
    connect(repository_, &GitRepository::commandFinished, this, [this](bool ok, const QString& title, const QString& output) {
        // 失敗以及推送、更新、抓取的結果進通知，像 PyCharm；其餘照舊只在狀態列
        // Failures and the results of push, update and fetch become notifications, as in PyCharm; the rest stay on
        // the status bar.
        const bool notable = !ok || QStringList{tr("Push"), tr("Update Project"), tr("Fetch")}.contains(title);
        if (!notable || !NotificationCenter::post(this, {.group = QStringLiteral("Git"),
                                                         .type = ok ? NotificationType::Information : NotificationType::Error,
                                                         .title = ok ? tr("%1 finished").arg(title) : tr("%1 failed").arg(title),
                                                         .content = ok ? QString() : output.trimmed()})) {
            emit message(ok ? tr("%1 finished").arg(title) : tr("%1 failed: %2").arg(title, output.section(u'\n', -1)));
        }
        reloadChangedEditors();
    });
    // 切回視窗時重新讀狀態：使用者可能在終端機裡用過 git
    // Re-read the status when the window comes back: the user may have used git in a terminal.
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) {
            repository_->scheduleRefresh();
        }
    });
}

void GitIntegration::showConflictsAfterRefresh() {
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = connect(repository_, &GitRepository::statusChanged, this, [this, connection] {
        disconnect(*connection);
        const QList<GitFileStatus>& files = repository_->status().files;
        if (std::any_of(files.begin(), files.end(), [](const GitFileStatus& file) { return file.conflicted; })) {
            showConflicts();
        }
    });
}

void GitIntegration::showConflicts() {
    offerConflicts(ConflictsDialog::showFor(window_, repository_, hooks_.saveAll));
}

void GitIntegration::offerConflicts(ConflictsDialog* dialog) {
    if (dialog != nullptr) {
        connect(dialog, &ConflictsDialog::sendRequested, this, &GitIntegration::sendRequested, Qt::UniqueConnection);
    }
}

void GitIntegration::showRejected(const QString& output, const QString& forAgent) {
    const QString title = tr("%1 failed").arg(tr("Commit"));
    if (!NotificationCenter::post(this, {.group = QStringLiteral("Git"),
                                         .type = NotificationType::Error,
                                         .title = title,
                                         .content = output,
                                         .actions = {{tr("Send to Agent"), [this, forAgent] { emit sendRequested(forAgent); }}},
                                         .sticky = true})) {
        emit message(tr("%1 failed: %2").arg(tr("Commit"), output.section(u'\n', -1)));
    }
    // 排版之類的 hook 會順便改檔案 / Hooks such as formatters change files on the way.
    reloadChangedEditors();
}

void GitIntegration::createDock(QDockWidget* tabifyWith) {
    commitPanel_ = new CommitPanel(repository_, window_);
    commitPanel_->setSaveAll(hooks_.saveAll);
    shelfPanel_ = new ShelfPanel(repository_, window_);
    shelfPanel_->setSaveAll(hooks_.saveAll);
    commitDock_ = new ToolDock(tr("Commit"), window_);
    commitDock_->setObjectName("CommitDock");
    // 和 PyCharm 一樣，Commit 工具視窗有 Changes 與 Shelf 兩個分頁 / As in PyCharm, the Commit tool window has Changes and Shelf tabs.
    commitTabs_ = new QTabWidget(commitDock_);
    commitTabs_->setDocumentMode(true);
    commitTabs_->addTab(commitPanel_, tr("Changes"));
    commitTabs_->addTab(shelfPanel_, tr("Shelf"));
    commitDock_->setWidget(commitTabs_);
    window_->addDockWidget(Qt::LeftDockWidgetArea, commitDock_);
    if (tabifyWith != nullptr) {
        window_->tabifyDockWidget(tabifyWith, commitDock_);
        tabifyWith->raise();
    }
    connect(commitPanel_, &CommitPanel::openFileRequested, this, [this](const QString& path) { hooks_.openFile(path); });
    connect(commitPanel_, &CommitPanel::diffRequested, this, &GitIntegration::showDiff);
    connect(commitPanel_, &CommitPanel::pushRequested, this, &GitIntegration::push);
    connect(commitPanel_, &CommitPanel::message, this, &GitIntegration::message);
    connect(commitPanel_, &CommitPanel::rejected, this, &GitIntegration::showRejected);
    connect(commitPanel_, &CommitPanel::shelveRequested, shelfPanel_, &ShelfPanel::shelve);
    connect(shelfPanel_, &ShelfPanel::message, this, &GitIntegration::message);
    connect(shelfPanel_, &ShelfPanel::shelved, this, &GitIntegration::showShelf);
    connect(commitPanel_, &CommitPanel::resolveRequested, this, [this](const QString& relative) {
        if (relative.isEmpty()) {
            resolveConflicts();
        } else {
            offerConflicts(ConflictsDialog::resolveFile(window_, repository_, hooks_.saveAll, relative));
        }
    });
}

void GitIntegration::createMenu(QMenuBar* menuBar) {
    // 快捷鍵照使用者的 PyCharm 鍵盤配置 / Shortcuts follow the user's PyCharm keymap.
    QMenu* menu = menuBar->addMenu(tr("&Git"));
    menu_ = menu;
    const auto add = [this, menu](const QString& text, const QList<QKeySequence>& shortcuts, auto slot) {
        QAction* action = menu->addAction(text);
        action->setShortcuts(shortcuts);
        connect(action, &QAction::triggered, this, slot);
        return action;
    };
    add(tr("Commit…"), {QKeySequence(Qt::CTRL | Qt::Key_K)}, [this] { showCommitPanel(); });
    add(tr("Push…"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_K)}, [this] { push(); });
    add(tr("Update Project…"), {QKeySequence(Qt::CTRL | Qt::Key_T)}, [this] { pull(); });
    add(tr("Fetch"), {}, [this] { fetch(); });
    add(tr("Resolve Conflicts…"), {}, [this] { resolveConflicts(); });
    menu->addSeparator();
    add(tr("Add File to VCS"), {QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_A)}, [this] { addCurrentFile(); });
    add(tr("Rollback File…"), {}, [this] { rollbackCurrentFile(); });
    add(tr("Move Lines to Another Changelist…"), {QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_M)},
        [this] { moveSelectedLines(); });
    add(tr("Show Diff"), {}, [this] {
        const QString path = currentFileInRepository();
        if (!path.isEmpty()) {
            showDiff(path);
        }
    });
    menu->addSeparator();
    // Shift+` 在美式鍵盤上是 ~，兩種寫法都登記 / Shift+` is ~ on a US keyboard, so both spellings are registered.
    add(tr("Branches…"), {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_QuoteLeft), QKeySequence(Qt::CTRL | Qt::Key_AsciiTilde)},
        [this] { showBranches(); });
    add(tr("New Branch…"), {}, [this] { newBranch(); });
    add(tr("Rebase…"), {}, [this] { rebase_->showRebaseDialog(); });
    add(tr("Worktrees…"), {}, [this] { showWorktrees(); });
    add(tr("Submodules…"), {}, [this] {
        if (requireRepository()) {
            showGitDialog<GitSubmodulesDialog>(window_, repository_, hooks_.openProject);
        }
    });
    add(tr("Refresh Status"), {}, [this] { repository_->scheduleRefresh(); });
    menu->addSeparator();
    extras_->addActions(menu);
    add(tr("Shelve Changes…"), {}, [this] {
        if (requireRepository()) {
            commitPanel_->shelveSelection();
        }
    });
    add(tr("Show Shelf"), {}, [this] { showShelf(); });
    menu->addSeparator();
    QAction* toggle = commitDock_->toggleViewAction();
    toggle->setText(tr("Commit Tool Window"));
    toggle->setShortcut(QKeySequence(Qt::ALT | Qt::Key_0));
    menu->addAction(toggle);
}

void GitIntegration::showOperationsPopup() {
    // 和 Git 選單是同一組動作，在游標附近彈出 / The same actions as the Git menu, popped up near the pointer.
    if (menu_ != nullptr) {
        menu_->exec(QCursor::pos());
    }
}

QWidget* GitIntegration::statusWidget() const {
    return branchButton_;
}

void GitIntegration::setProjectRoot(const QString& root) {
    repository_->setProjectRoot(root);
}

void GitIntegration::moveSelectedLines() {
    const QPointer<CodeEditor> target = hooks_.currentEditor();
    if (!target || !requireRepository()) {
        return;
    }
    const QString path = target->filePath();
    const auto relative = repository_->relativePath(path);
    const auto cursor = target->textCursor();
    const int first = cursor.selectionStart();
    const int end = cursor.selectionEnd();
    const auto captured = target->currentText();
    if (relative.isEmpty() || !repository_->prepareWrite(this, hooks_.saveAll,
            [this, target, path, first, end, captured] {
        if (target && target == hooks_.currentEditor() && target->filePath() == path &&
            target->currentText() == captured && target->textCursor().selectionStart() == first &&
            target->textCursor().selectionEnd() == end) {
            moveSelectedLines();
        }
    })) {
        return;
    }
    const auto* doc = target->document();
    commitPanel_->moveChangedLines(relative, doc->findBlock(first).blockNumber() + 1,
                                   doc->findBlock(qMax(first, end - 1)).blockNumber() + 1);
}

void GitIntegration::attachEditor(CodeEditor* editor) {
    auto* git = new EditorGit(editor, repository_);
    connect(editor, &CodeEditor::largeFileModeEntered, git, &QObject::deleteLater);
}

bool GitIntegration::requireRepository() {
    if (repository_->isValid()) {
        return true;
    }
    emit message(tr("The project is not in a Git repository"));
    return false;
}

void GitIntegration::showCommitPanel() {
    if (!requireRepository()) {
        return;
    }
    commitDock_->show();
    commitDock_->raise();
    commitTabs_->setCurrentWidget(commitPanel_);
    commitPanel_->focusMessage();
}

void GitIntegration::showShelf() {
    if (!requireRepository()) {
        return;
    }
    commitDock_->show();
    commitDock_->raise();
    commitTabs_->setCurrentWidget(shelfPanel_);
    shelfPanel_->refresh();
}

void GitIntegration::showBranchButton(bool shown) {
    // 狀態列有訊息時會先收起這個按鈕，訊息消失再放回來；這時直接顯示會和訊息疊在一起，所以只取消「明確隱藏」
    // The status bar hides this button while it shows a message and brings it back afterwards. Showing it now would
    // draw it over the message, so only the explicit hiding is lifted.
    const auto* bar = qobject_cast<QStatusBar*>(branchButton_->parentWidget());
    if (shown && bar != nullptr && !bar->currentMessage().isEmpty()) {
        branchButton_->setAttribute(Qt::WA_WState_ExplicitShowHide, false);
        return;
    }
    branchButton_->setVisible(shown);
}

void GitIntegration::updateBranchButton() {
    const GitStatus& status = repository_->status();
    showBranchButton(repository_->isValid());
    QString text = status.branch.isEmpty() ? tr("detached %1").arg(status.headOid.left(kShortOidLength)) : status.branch;
    if (status.ahead > 0) {
        text += QStringLiteral(" ↑%1").arg(status.ahead);
    }
    if (status.behind > 0) {
        text += QStringLiteral(" ↓%1").arg(status.behind);
    }
    branchButton_->setText(text);
}

void GitIntegration::showBranches() {
    if (!requireRepository()) {
        return;
    }
    repository_->run({QStringLiteral("branch"), QStringLiteral("-a"),
                      QStringLiteral("--format=%(HEAD)%00%(refname)%00%(upstream:short)")},
                     GitRepository::Lane::Read, this, [this](bool ok, const QByteArray& output, const QString& errorText) {
                         if (!ok) {
                             emit message(errorText.trimmed());
                             return;
                         }
                         showBranchList(parseGitBranches(output));
                     });
}

void GitIntegration::showBranchList(const QList<GitBranch>& branches) {
    auto* dialog = new QuickOpenDialog(window_, tr("Git branches"));
    connect(repository_, &GitRepository::rootChanged, dialog, &QDialog::reject);
    auto* create = new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_N), dialog);
    connect(create, &QShortcut::activated, this, [this, dialog] {
        dialog->reject();
        newBranch();
    });
    auto* rename = new QShortcut(dialog);
    rename->setKeys({QKeySequence(Qt::Key_F2), QKeySequence(Qt::SHIFT | Qt::Key_F6)});
    connect(rename, &QShortcut::activated, dialog, [dialog] {
        dialog->setProperty("renameBranch", true);
        static_cast<QDialog*>(dialog)->accept();
    });
    QList<QuickItem> items{{tr("New Branch…"), QString(), QVariantList{static_cast<int>(BranchEntry::New), QString()}}};
    for (const GitBranch& branch : branches) {
        const QString detail = branch.current ? tr("current") : branch.remote ? tr("remote") : branch.upstream;
        const BranchEntry kind = branch.remote ? BranchEntry::Remote : BranchEntry::Local;
        items.append({branch.name, detail, QVariantList{static_cast<int>(kind), branch.name}});
    }
    dialog->setKeepOrder(true);
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this, branches, dialog](const QVariant& data) {
        const QVariantList entry = data.toList();
        const auto kind = static_cast<BranchEntry>(entry.value(0).toInt());
        if (dialog->property("renameBranch").toBool()) {
            if (kind == BranchEntry::Local) {
                renameBranch(entry.value(1).toString());
            }
            return;
        }
        if (kind == BranchEntry::New) {
            newBranch();
        } else {
            checkout(entry.value(1).toString(), kind == BranchEntry::Remote, branches);
        }
    });
    dialog->popup();
}

void GitIntegration::checkout(const QString& name, bool remote, const QList<GitBranch>& branches) {
    if (!repository_->prepareWrite(this, hooks_.saveAll, [this, name, remote, branches] {
            checkout(name, remote, branches);
        })) {
        return;
    }
    QStringList arguments{QStringLiteral("switch")};
    QString target = name;
    if (remote) {
        // 遠端分支：已有同名本地分支就切過去，否則建立追蹤它的本地分支
        // A remote branch: switch to a local branch of the same name, or create one that tracks it.
        const QString local = name.section(u'/', 1);
        const bool exists = std::any_of(branches.begin(), branches.end(),
                                        [&local](const GitBranch& branch) { return !branch.remote && branch.name == local; });
        if (exists) {
            target = local;
        } else {
            arguments.append(QStringLiteral("--track"));
        }
    }
    arguments.append(target);
    repository_->runCommand(tr("Checkout %1").arg(target), arguments);
}

void GitIntegration::renameBranch(const QString& branch) {
    const auto expected = repository_->checkpoint();
    const auto name = QInputDialog::getText(window_, tr("Rename Local Branch"), tr("Branch name:"),
                                            QLineEdit::Normal, branch).trimmed();
    if (!name.isEmpty() && name != branch && expected == repository_->checkpoint()) {
        repository_->runCommand(tr("Rename Local Branch"), {"branch", "-m", "--", branch, name});
    }
}

void GitIntegration::showWorktrees() {
    if (requireRepository()) {
        openWorktrees();
    }
}

GitWorktreesDialog* GitIntegration::openWorktrees() {
    return showGitDialog<GitWorktreesDialog>(window_, repository_, GitWorktreesDialog::Hooks{hooks_.openProject, hooks_.reviewProject,
                                                                                             QDir(configDirectory()).filePath(QStringLiteral("checkpoints")),
                                                                                             hooks_.agents ? hooks_.agents() : nullptr, hooks_.launchAgent, {}, hooks_.chooseIssue,
                                                                                             hooks_.coordinate, hooks_.integration, hooks_.draft});
}

void GitIntegration::newWorktree(const WorktreeStart& start) {
    if (requireRepository()) {
        openWorktrees()->newWorktree(start);
    }
}

void GitIntegration::newBranch(const QString& start) {
    if (!requireRepository()) {
        return;
    }
    // 從別的分支開新分支會換掉工作目錄裡的檔案：先存檔 / Branching from elsewhere replaces files in the working tree: save first.
    if (!start.isEmpty() && !repository_->prepareWrite(this, hooks_.saveAll, [this, start] { newBranch(start); })) {
        return;
    }
    bool accepted = false;
    const auto expected = repository_->checkpoint();
    const QString title = start.isEmpty() ? tr("New Branch") : tr("New Branch from %1").arg(start);
    const QString name = QInputDialog::getText(window_, title, tr("Branch name:"), QLineEdit::Normal,
                                               QString(), &accepted).trimmed();
    if (accepted && !name.isEmpty() && expected == repository_->checkpoint()) {
        QStringList arguments{QStringLiteral("switch"), QStringLiteral("-c"), name};
        if (!start.isEmpty()) {
            arguments.append(start);
        }
        repository_->runCommand(tr("New branch %1").arg(name), arguments);
    }
}

void GitIntegration::loadBranches(QObject* context, std::function<void(const QList<GitBranch>&)> done) {
    if (!requireRepository()) {
        return;
    }
    // 最近有提交的分支排在前面，像 PyCharm 分支彈出選單的最近分支
    // Branches with the newest commits come first, like the recent branches of PyCharm's branch popup.
    repository_->run({QStringLiteral("branch"), QStringLiteral("-a"), QStringLiteral("--sort=-committerdate"),
                      QStringLiteral("--format=%(HEAD)%00%(refname)%00%(upstream:short)")},
                     GitRepository::Lane::Read, context,
                     [this, done = std::move(done)](bool ok, const QByteArray& output, const QString& errorText) {
                         if (!ok) {
                             emit message(errorText.trimmed());
                             return;
                         }
                         done(parseGitBranches(output));
                     });
}

void GitIntegration::mergeIntoCurrent(const QString& branch) {
    if (!requireRepository() ||
        !repository_->prepareWrite(this, hooks_.saveAll, [this, branch] { mergeIntoCurrent(branch); })) {
        return;
    }
    // --no-edit：用 git 的預設合併訊息，不會等一個不存在的編輯器 / Use git's default merge message; no editor to wait for.
    emit message(tr("Merging %1…").arg(branch));
    repository_->runCommand(tr("Merge %1").arg(branch), {QStringLiteral("merge"), QStringLiteral("--no-edit"), branch}, {},
                            [this](bool ok) {
                                if (!ok) {
                                    showConflictsAfterRefresh();
                                }
                            });
}

void GitIntegration::rebaseCurrentOnto(const QString& upstream) {
    rebase_->showRebaseDialog(upstream);
}

void GitIntegration::compareWithCurrent(const QString& branch) {
    if (!requireRepository()) {
        return;
    }
    struct Comparison {
        QString log;
        QString diff;
        QString error;
    };
    auto result = std::make_shared<Comparison>();
    repository_->runTask(GitRepository::Lane::Read, this, [branch, result](const GitContext& ctx) {
        const QStringList logArgs{"log", "--left-right", "--no-decorate", "--format=%m %h %s", QStringLiteral("HEAD...") + branch, "--"};
        const auto commits = runGitWorker(ctx, logArgs, {}, kMaxGitPatchBytes);
        if (!commits.ok) {
            result->error = commits.error;
            return;
        }
        result->log = QString::fromUtf8(commits.data).trimmed();
        const QStringList diffArgs{"-c", "core.quotepath=false", "diff", "--no-ext-diff", "--no-textconv", "-M", "HEAD", branch, "--"};
        const auto changes = runGitWorker(ctx, diffArgs, {}, kMaxGitPatchBytes);
        result->diff = changes.ok ? QString::fromUtf8(changes.data) : changes.error;
    }, [this, branch, result] {
        const QString current = repository_->status().branch.isEmpty() ? QStringLiteral("HEAD") : repository_->status().branch;
        const QString title = tr("Compare %1 with %2").arg(branch, current);
        if (!result->error.isEmpty()) {
            showDiffWindow(window_, title, result->error);
            return;
        }
        const QString commits = result->log.isEmpty() ? tr("No commits differ.") : result->log;
        const QString files = result->diff.isEmpty() ? tr("No files differ.") : result->diff;
        showDiffWindow(window_, title,
                       tr("Commits only in %1 are marked >, commits only in %2 are marked <.").arg(branch, current) +
                           QStringLiteral("\n\n") + commits + QStringLiteral("\n\n") + files);
    });
}

void GitIntegration::deleteBranch(const QString& name, bool remote) {
    if (!requireRepository()) {
        return;
    }
    const auto expected = repository_->checkpoint();
    const QString question = remote ? tr("Delete the remote branch %1? It is removed from the remote for everyone.").arg(name)
                                    : tr("Delete the local branch %1?").arg(name);
    if (QMessageBox::question(window_, tr("Delete Branch"), question, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) !=
            QMessageBox::Yes ||
        expected != repository_->checkpoint()) {
        return;
    }
    if (remote) {
        // origin/feature → git push origin --delete feature
        repository_->runCommand(tr("Delete %1").arg(name), {QStringLiteral("push"), name.section(u'/', 0, 0),
                                                            QStringLiteral("--delete"), name.section(u'/', 1)});
        return;
    }
    repository_->runCommand(tr("Delete %1").arg(name), {QStringLiteral("branch"), QStringLiteral("-d"), name}, {},
                            [this, name](bool ok) {
                                if (!ok) {
                                    forceDeleteBranch(name);
                                }
                            });
}

void GitIntegration::forceDeleteBranch(const QString& name) {
    // -d 拒絕刪掉還沒合併的分支；像 PyCharm 一樣再問一次，確定才用 -D
    // -d refuses a branch that is not merged yet; ask once more, as PyCharm does, before using -D.
    const auto expected = repository_->checkpoint();
    if (QMessageBox::warning(window_, tr("Delete Branch"),
                             tr("Git could not delete %1; it may not be fully merged. Delete it anyway? Its unmerged "
                                "commits will be lost.").arg(name),
                             QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes &&
        expected == repository_->checkpoint()) {
        repository_->runCommand(tr("Delete %1").arg(name), {QStringLiteral("branch"), QStringLiteral("-D"), name});
    }
}

void GitIntegration::push() {
    if (!requireRepository()) {
        return;
    }
    const GitStatus& status = repository_->status();
    if (!status.upstream.isEmpty() || status.branch.isEmpty()) {
        startPush({});
        return;
    }
    // 還沒有上游分支時，推到遠端的同名分支並設為上游，和 PyCharm 的推送對話框一樣；
    // 遠端不只一個時讓使用者選（預設 origin）。遠端清單在讀取佇列裡非同步取得。
    // Without an upstream, push to the same-named branch on a remote and track it, as PyCharm's Push
    // dialog does; with several remotes the user picks one (origin by default). The list is read
    // asynchronously on the read lane.
    const QString branch = status.branch;
    const auto expected = repository_->checkpoint();
    repository_->run({QStringLiteral("remote")}, GitRepository::Lane::Read, this,
                     [this, branch, expected](bool ok, const QByteArray& output, const QString& errorText) {
                         if (!ok) {
                             emit message(errorText.trimmed());
                             return;
                         }
                         if (expected != repository_->checkpoint()) {
                             return;
                         }
                         const QStringList remotes = parseGitRemotes(output);
                         if (remotes.isEmpty()) {
                             emit message(tr("Add a remote to the repository before pushing"));
                         } else if (remotes.size() == 1) {
                             startPush({QStringLiteral("--set-upstream"), remotes.first(), branch});
                         } else {
                             chooseRemoteAndPush(remotes, branch);
                         }
                     });
}

void GitIntegration::chooseRemoteAndPush(const QStringList& remotes, const QString& branch) {
    // 用 open() 而不是 exec()：等待選擇時視窗或倉庫可能已經換掉
    // open() rather than exec(): the window or the repository may change while the user decides.
    auto* dialog = new QInputDialog(window_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Push"));
    dialog->setLabelText(tr("Push %1 to remote:").arg(branch));
    dialog->setComboBoxItems(remotes);
    dialog->setComboBoxEditable(false);
    dialog->setTextValue(remotes.value(defaultPushRemote(remotes)));
    const auto expected = repository_->checkpoint();
    connect(repository_, &GitRepository::rootChanged, dialog, &QDialog::reject);
    connect(dialog, &QInputDialog::textValueSelected, this, [this, branch, expected](const QString& remote) {
        if (expected == repository_->checkpoint() && !remote.isEmpty()) {
            startPush({QStringLiteral("--set-upstream"), remote, branch});
        }
    });
    dialog->open();
}

void GitIntegration::startPush(const QStringList& upstream) {
    emit message(tr("Pushing…"));
    repository_->runCommand(tr("Push"), QStringList{QStringLiteral("push")} + upstream);
}

void GitIntegration::pull() {
    if (!requireRepository() || !repository_->prepareWrite(this, hooks_.saveAll, [this] { pull(); })) {
        return;
    }
    // 預設只快轉：不會在背後產生合併提交；可在 Settings › Version Control 改成 rebase 或 merge
    // Fast-forward only by default: no merge commit behind the user's back; Settings › Version Control
    // can switch it to rebase or merge.
    emit message(tr("Updating…"));
    const QString method = openSettings()->value(QLatin1StringView(settings_keys::kGitUpdateMethod),
                                                 QLatin1StringView(settings_defaults::kUpdateMethod)).toString();
    const QString option = method == QStringLiteral("rebase") ? QStringLiteral("--rebase")
                           : method == QStringLiteral("merge") ? QStringLiteral("--no-rebase")
                                                               : QStringLiteral("--ff-only");
    repository_->runCommand(tr("Update Project"), {QStringLiteral("pull"), option});
}

void GitIntegration::fetch() {
    if (requireRepository()) {
        repository_->runCommand(tr("Fetch"), {QStringLiteral("fetch"), QStringLiteral("--all"), QStringLiteral("--prune")});
    }
}

QString GitIntegration::currentFileInRepository() {
    CodeEditor* editor = hooks_.currentEditor ? hooks_.currentEditor() : nullptr;
    if (!requireRepository() || editor == nullptr) {
        return {};
    }
    if (repository_->relativePath(editor->filePath()).isEmpty()) {
        emit message(tr("The file is outside the repository"));
        return {};
    }
    return editor->filePath();
}

void GitIntegration::addCurrentFile() {
    const QString path = currentFileInRepository();
    if (path.isEmpty()) {
        return;
    }
    const QPointer<CodeEditor> editor = hooks_.currentEditor();
    if (repository_->prepareWrite(this, hooks_.saveAll, [this, editor, path] {
            if (editor && editor == hooks_.currentEditor() && editor->filePath() == path) {
                addCurrentFile();
            }
        })) {
        commitPanel_->stageFile(repository_->relativePath(path));
    }
}

void GitIntegration::rollbackCurrentFile() {
    const QString path = currentFileInRepository();
    if (path.isEmpty()) {
        return;
    }
    const QString relative = repository_->relativePath(path);
    const QList<GitFileStatus>& files = repository_->status().files;
    const auto entry = std::find_if(files.begin(), files.end(), [&relative](const GitFileStatus& file) { return file.path == relative; });
    if (entry == files.end() || entry->untracked) {
        emit message(tr("%1 has no changes to roll back").arg(QFileInfo(path).fileName()));
        return;
    }
    const bool added = entry->isAdded();
    const auto expected = repository_->checkpoint();
    const QPointer<CodeEditor> editor = hooks_.currentEditor();
    const auto before = editor->currentText();
    if (QMessageBox::question(window_, tr("Rollback"), tr("Roll back the changes in %1? Local changes are lost.").arg(relative),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes ||
        expected != repository_->checkpoint() || !editor || editor->filePath() != path || editor->currentText() != before) {
        return;
    }
    QStringList arguments{"--literal-pathspecs", "restore", "--staged"};
    if (!added) {
        arguments.append({QStringLiteral("--source=HEAD"), QStringLiteral("--worktree")});
    }
    arguments.append({QStringLiteral("--"), relative});
    // 還原的是磁碟上的檔案；編輯器裡未存的修改也一起丟掉，重新讀檔
    // The file on disk is restored; unsaved edits in the editor are dropped too by reloading it.
    repository_->runCommand(tr("Rollback"), arguments, {}, [editor, path, before](bool ok) {
        if (ok && editor && editor->filePath() == path && editor->currentText() == before) {
            reloadKeepingPosition(editor);
        }
    });
}

void GitIntegration::resolveConflicts() {
    if (!requireRepository()) {
        return;
    }
    const QList<GitFileStatus>& files = repository_->status().files;
    if (std::none_of(files.begin(), files.end(), [](const GitFileStatus& file) { return file.conflicted; })) {
        // 狀態可能是舊的（例如在終端機裡合併過），順便重新讀取 / The status may be stale (a merge in a terminal), so re-read it.
        repository_->scheduleRefresh();
        emit message(tr("There are no merge conflicts"));
        return;
    }
    showConflicts();
}

// submodule 沒有文字內容可並排，列出兩個提交之間的紀錄 / A submodule has no text to put side by side; list the commits between
// the two versions.
void GitIntegration::showSubmoduleDiff(const QString& relative) {
    const QString base = repository_->status().headOid.isEmpty() ? QStringLiteral("--cached") : QStringLiteral("HEAD");
    repository_->run({"--literal-pathspecs", "-c", "core.quotepath=false", "diff", "--submodule=log", "--ignore-submodules=dirty", base, "--", relative},
                     GitRepository::Lane::Read, this, [this, relative](bool ok, const QByteArray& output, const QString& error) {
        showDiffWindow(window_, tr("Diff: %1").arg(relative), ok ? QString::fromUtf8(output) : error);
    });
}

void GitIntegration::showDiff(const QString& absolutePath) {
    const QString relative = repository_->relativePath(absolutePath);
    if (relative.isEmpty()) {
        return;
    }
    QStringList pathspec{relative};
    for (const GitFileStatus& file : repository_->status().files) {
        if (file.path != relative) {
            continue;
        }
        if (file.submodule) {
            showSubmoduleDiff(relative);
            return;
        }
        if (!file.originalPath.isEmpty()) {
            pathspec.append(file.originalPath);
        }
    }
    // 還沒有任何提交時沒有 HEAD，只能和索引比 / Before the first commit there is no HEAD; compare with the index.
    const QString base = repository_->status().headOid.isEmpty() ? QStringLiteral("--cached") : QStringLiteral("HEAD");
    struct Preview {
        QString current;
        QString unified;
        QString error;
    };
    auto preview = std::make_shared<Preview>();
    repository_->runTask(GitRepository::Lane::Read, this, [absolutePath, base, pathspec, preview](const GitContext& ctx) {
        const QStringList args{"--literal-pathspecs", "-c", "core.quotepath=false", "diff",
                               "--no-ext-diff", "--no-textconv", "-M", base, "--"};
        const auto result = runGitWorker(ctx, args + pathspec, {}, kMaxGitPatchBytes);
        if (!result.ok || result.data.isEmpty()) {
            preview->error = result.error;
            return;
        }
        preview->unified = QString::fromUtf8(result.data);
        QFile file(absolutePath);
        if (file.open(QIODevice::ReadOnly)) {
            const auto bytes = file.read(kMaxGitPatchBytes + 1);
            if (bytes.size() > kMaxGitPatchBytes || bytes.contains('\0')) {
                preview->error = tr("Unable to preview this file as text.");
            } else {
                preview->current = QString::fromUtf8(bytes).replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
            }
        }
    }, [this, absolutePath, relative, preview] {
        if (!preview->error.isEmpty() || preview->unified.isEmpty()) {
            showDiffWindow(window_, tr("Diff: %1").arg(relative), preview->error);
            return;
        }
        const auto open = hooks_.editors ? hooks_.editors() : QList<CodeEditor*>();
        for (const auto* editor : open) {
            if (QDir::cleanPath(editor->filePath()) == QDir::cleanPath(absolutePath)) {
                preview->current = editor->currentText();
                break;
            }
        }
        extras_->showSideBySide(absolutePath, preview->current, preview->unified);
    });
}

void GitIntegration::reloadChangedEditors() {
    if (!hooks_.editors) {
        return;
    }
    // git 換掉了磁碟上的檔案（切換分支、拉取、還原）：沒修改過的編輯器跟著重新讀檔
    // git replaced files on disk (checkout, pull, rollback): editors without edits reload them.
    for (CodeEditor* editor : hooks_.editors()) {
        const QString path = editor->filePath();
        if (path.isEmpty() || !QFileInfo::exists(path) || repository_->relativePath(path).isEmpty()) {
            continue;
        }
        if (!editor->changedOnDisk()) {
            continue;
        }
        if (editor->document()->isModified()) {
            emit log(tr("%1 changed on disk but has unsaved edits; it was not reloaded").arg(path));
            continue;
        }
        reloadKeepingPosition(editor);
    }
}

}  // namespace je
