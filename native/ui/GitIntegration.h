#pragma once

#include "core/GitParse.h"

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

class CodeEditor;
class CommitPanel;
class GitExtras;
class GitRebaseFlow;
class GitRepository;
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
    };

    GitIntegration(QMainWindow* window, QDockWidget* tabifyWith, Hooks hooks);

    void createMenu(QMenuBar* menuBar);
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

public:
    /// 顯示並聚焦 Commit 工具視窗 / Show and focus the Commit tool window.
    void showCommitPanel();
    /// 顯示 Commit 工具視窗的 Shelf 分頁 / Show the Shelf tab of the Commit tool window.
    void showShelf();

private:
    void createDock(QDockWidget* tabifyWith);
    void showBranches();
    void showBranchList(const QList<GitBranch>& branches);
    void checkout(const QString& name, bool remote, const QList<GitBranch>& branches);
    void moveSelectedLines();
    void renameBranch(const QString& branch);
    void newBranch();
    void push();
    void chooseRemoteAndPush(const QStringList& remotes, const QString& branch);
    void startPush(const QStringList& upstream);
    void pull();
    void fetch();
    void addCurrentFile();
    void rollbackCurrentFile();
    /// Git › Resolve Conflicts…：開啟衝突清單 / Open the list of conflicted files.
    void resolveConflicts();
    void showDiff(const QString& absolutePath);
    void updateBranchButton();
    void reloadChangedEditors();
    QString currentFileInRepository();
    bool requireRepository();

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
