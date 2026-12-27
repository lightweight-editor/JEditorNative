#pragma once

#include "core/AgentLaunch.h"
#include "core/GitParse.h"
#include "ui/IntegrationDraftDialog.h"

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

class QDockWidget;
class QMainWindow;
class QMenu;
class QMenuBar;
class QTabWidget;
class QToolButton;
class QWidget;

namespace je {

class AgentMonitor;
class CodeEditor;
class CommitPanel;
class ConflictsDialog;
class GitExtras;
class GitRebaseFlow;
class GitRepository;
class GitWorktreesDialog;
struct WorktreeStart;
struct Coordination;
struct IntegrationReport;
class ShelfPanel;

/// `git remote` 的輸出：每行一個遠端名稱；略過空行與會被當成選項的名稱。
/// The output of `git remote`: one remote name per line; blank lines and names that would read as an
/// option are skipped.
inline QStringList parseGitRemotes(const QByteArray& output) {
    QStringList remotes;
    for (const QByteArray& line : output.split('\n')) {
        const QString name = QString::fromUtf8(line).trimmed();
        if (!name.isEmpty() && !name.startsWith(u'-') && !remotes.contains(name)) {
            remotes.append(name);
        }
    }
    return remotes;
}

/// 推送對話框預先選的遠端：有 origin 就選它，否則第一個 / The remote preselected for a push: origin when
/// present, otherwise the first.
inline qsizetype defaultPushRemote(const QStringList& remotes) {
    const qsizetype origin = remotes.indexOf(QStringLiteral("origin"));
    return origin >= 0 ? origin : 0;
}

/// 主視窗的 Git 功能：Commit 工具視窗、Git 選單、狀態列上的分支、編輯器的變更標記。
/// The main window's Git features: the Commit tool window, the Git menu, the branch in the status
/// bar and the editors' change markers.
///
/// Kept apart from MainWindow so the window only creates it and forwards a few events (project
/// opened, file opened). Refreshes are event-driven: after a save, when the window is activated and
/// after every git command, never on a timer loop.
class GitIntegration : public QObject {
    Q_OBJECT

public:
    /// 主視窗提供的動作 / What the main window provides.
    struct Hooks {
        std::function<CodeEditor*()> currentEditor;
        std::function<QList<CodeEditor*>()> editors;
        std::function<void(const QString& path)> openFile;
        std::function<bool(std::function<void()>)> saveAll;
        /// 開專案（複製遠端倉庫之後）/ Open a project, after cloning.
        std::function<void(const QString& path)> openProject;
        /// 開啟另一個資料夾的審查視窗 / Open the review window of another folder.
        std::function<void(const QString& path)> reviewProject;
        /// 代理的狀態，工作樹總覽要用 / The agents' state, for the worktree overview.
        std::function<AgentMonitor*()> agents;
        /// 在這個資料夾的視窗啟動代理 / Starts an agent in the window of this folder.
        std::function<void(const QString& folder, const AgentRequest& request)> launchAgent;
        /// 選一個議題，再以 newWorktree 開工 / Choose an issue, which then starts through newWorktree.
        std::function<void()> chooseIssue = {};
        std::function<void(const Coordination&)> coordinate = {};
        std::function<void(const IntegrationReport&)> integration = {};
        IntegrationDraftHooks draft = {};
    };

    GitIntegration(QMainWindow* window, QDockWidget* tabifyWith, Hooks hooks);

    void createMenu(QMenuBar* menuBar);
    QMenu* menu() const { return menu_; }
    QWidget* statusWidget() const;
    void setProjectRoot(const QString& root);
    void attachEditor(CodeEditor* editor);
    GitExtras* extras() const { return extras_; }
    GitRepository* repository() const { return repository_; }
    /// PyCharm 的 VCS Operations 彈出選單（Alt+`）/ PyCharm's VCS Operations popup (Alt+`).
    void showOperationsPopup();

signals:
    void log(const QString& text);
    void message(const QString& text);
    /// 把文字交給代理 / Hand this text to an agent.
    void sendRequested(const QString& text);

public:
    /// 顯示並聚焦 Commit 工具視窗 / Show and focus the Commit tool window.
    void showCommitPanel();
    /// 顯示 Commit 工具視窗的 Shelf 分頁 / Show the Shelf tab of the Commit tool window.
    void showShelf();

    // 主工具列的 VCS 小工具與分支彈出選單用的操作（MainToolbarWidgets）
    // The operations behind the main toolbar's VCS widget and its branch popup (MainToolbarWidgets).
    void checkout(const QString& name, bool remote, const QList<GitBranch>& branches);
    /// start 非空時從那個分支或版本開新分支 / With a start, the new branch begins at that branch or revision.
    void newBranch(const QString& start = {});
    void push();
    void pull();
    /// 讀本地與遠端分支，最近有提交的在前 / Read the local and remote branches, newest commits first.
    void loadBranches(QObject* context, std::function<void(const QList<GitBranch>&)> done);
    void mergeIntoCurrent(const QString& branch);
    /// 打開 Git › Rebase… 並預先填好 upstream / Open Git › Rebase… with upstream filled in.
    void rebaseCurrentOnto(const QString& upstream);
    /// 分支和目前 HEAD 之間的提交與差異 / The commits and the diff between a branch and the current HEAD.
    void compareWithCurrent(const QString& branch);
    void deleteBranch(const QString& name, bool remote);
    void showWorktrees();
    /// 開啟工作樹清單並接著新增一個 / Opens the list of worktrees and goes on to add one.
    void newWorktree(const WorktreeStart& start);
    /// 不在 Git 倉庫裡時說明並回傳 false / Says so and returns false outside a Git repository.
    bool requireRepository();

private:
    GitWorktreesDialog* openWorktrees();
    void createDock(QDockWidget* tabifyWith);
    void showBranches();
    void showBranchList(const QList<GitBranch>& branches);
    void moveSelectedLines();
    void renameBranch(const QString& branch);
    void chooseRemoteAndPush(const QStringList& remotes, const QString& branch);
    void startPush(const QStringList& upstream);
    /// 下一次狀態更新後若有衝突就開衝突清單 / After the next status refresh, open the conflict list if there are conflicts.
    void showConflictsAfterRefresh();
    void forceDeleteBranch(const QString& name);
    void fetch();
    void addCurrentFile();
    void rollbackCurrentFile();
    /// Git › Resolve Conflicts…：開啟衝突清單 / Open the list of conflicted files.
    void resolveConflicts();
    void showDiff(const QString& absolutePath);
    void showSubmoduleDiff(const QString& relative);
    void updateBranchButton();
    void reloadChangedEditors();
    void showConflicts();
    void offerConflicts(ConflictsDialog* dialog);
    void showRejected(const QString& output, const QString& forAgent);
    QString currentFileInRepository();
    void showBranchButton(bool shown);

    QMainWindow* window_;
    Hooks hooks_;
    GitRepository* repository_;
    CommitPanel* commitPanel_ = nullptr;
    ShelfPanel* shelfPanel_ = nullptr;
    QTabWidget* commitTabs_ = nullptr;
    QDockWidget* commitDock_ = nullptr;
    QToolButton* branchButton_;
    QMenu* menu_ = nullptr;
    GitExtras* extras_ = nullptr;
    // 變基：Git › Rebase… 與 Git Log 的互動式變基 / Rebasing: Git › Rebase… and the Git Log's interactive rebase.
    GitRebaseFlow* rebase_ = nullptr;
};

}  // namespace je
