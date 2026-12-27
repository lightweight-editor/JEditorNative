#pragma once

#include "core/AgentLaunch.h"
#include "core/GitWorktrees.h"
#include "core/WorktreeCleanup.h"
#include "core/WorktreeOverview.h"
#include "ui/IntegrationDraftDialog.h"

#include <QDialog>
#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

class QLabel;
class QPushButton;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class AgentMonitor;
class GitRepository;
struct Coordination;
struct IntegrationReport;
struct WorktreeComparison;

/// 開啟一個資料夾當專案，由主視窗問要用哪個視窗 / Open a folder as a project; the main window asks which window to use.
using OpenFolder = std::function<void(const QString& path)>;

/// 從議題開工時先填好的 / Filled in beforehand when work starts from an issue.
struct WorktreeStart {
    QString branch;
    QString prompt;
};

/// Git › Worktrees…：列出工作樹，可以審查、新增、開啟與移除。每個工作樹是同一個倉庫的另一個資料夾，簽出另一個分支。
/// 開著時定期更新每個工作樹還有幾處沒看、最後變動時間與測試結果；關掉就不再讀。
/// Git › Worktrees…: lists the worktrees to review, add, open and remove. Each is another folder of the same repository with
/// another branch checked out. While it is open it keeps up with what is left to review in each one, when it last changed and
/// how its tests went; nothing is read once it is closed.
class GitWorktreesDialog final : public QDialog {
    Q_OBJECT

public:
    struct Hooks {
        OpenFolder open;
        /// 直接開啟這個資料夾的審查視窗 / Go straight to the review window of this folder.
        OpenFolder review;
        QString checkpointsFolder;
        /// 沒有時不顯示代理 / Agents are left out without it.
        AgentMonitor* agents = nullptr;
        /// 在這個資料夾自己的視窗執行準備指令並啟動代理 / Run the setup and start the agent in this folder's own window.
        std::function<void(const QString& folder, const AgentRequest& request)> launch;
        /// 不找安裝的 gh 或 glab，測試用 / Instead of the installed gh or glab, for tests.
        std::optional<RequestClient> client = {};
        /// 選一個議題，再以 newWorktree 開工 / Choose an issue, which then starts through newWorktree.
        std::function<void()> chooseIssue = {};
        std::function<void(const Coordination&)> coordinate = {};
        std::function<void(const IntegrationReport&)> integration = {};
        IntegrationDraftHooks draft = {};
    };

    GitWorktreesDialog(QWidget* parent, GitRepository* repository, Hooks hooks);
    ~GitWorktreesDialog() override;
    void done(int result) override;

    /// 新增工作樹，先填好分支與要做的事；那個分支已經有工作樹時，在那裡啟動代理
    /// Adds a worktree with the branch and the task filled in. When a worktree has that branch already, the agent starts there.
    void newWorktree(const WorktreeStart& start);

private:
    void refresh();
    void fill(const QList<GitWorktree>& worktrees);
    void showState(QTreeWidgetItem* item, const GitWorktree& worktree) const;
    void showProgress(QTreeWidgetItem* item, const WorktreeState& state) const;
    void showAgents();
    void readStates();
    void readNext(QStringList waiting, qint64 startedAt);
    /// 問每個分支的 PR；要連線，所以比其他狀態少問 / Asks for each branch's pull request. It goes over the network, so less often than for the rest.
    void readRequests();
    void showRequest(QTreeWidgetItem* item, const GitWorktree& worktree) const;
    void cleanUp();
    void reviewCurrent();
    void updateButtons();
    QList<GitWorktree> markedTrees() const;
    void updatePairs();
    void compare(QWidget* parent, const GitWorktree& first, const WorktreeComparison* sampled = nullptr);
    const GitWorktree* current() const;
    void addWorktree(const WorktreeStart& start = {});
    void askNewWorktree(const QStringList& branches, const QStringList& starts, const WorktreeStart& start);
    void openCurrent();
    void startAgent(const QString& prompt = {});
    void removeCurrent();
    void confirmRemoval(const GitWorktree& worktree, bool changed);

    GitRepository* repository_;
    Hooks hooks_;
    QList<GitWorktree> worktrees_;
    /// 依 pathKey；更新時先留著舊的 / By pathKey; the old ones stay until they are read again.
    QHash<QString, WorktreeState> states_;
    /// 依分支 / By branch.
    QHash<QString, BranchRequest> requests_;
    Forge forge_ = Forge::GitHub;
    QElapsedTimer requestsRead_;
    bool readingRequests_ = false;
    std::shared_ptr<std::atomic_bool> cancelled_;
    QTimer* timer_;
    bool reading_ = false;
    QTreeWidget* list_;
    QPushButton* review_;
    QPushButton* compare_;
    QPushButton* pairs_;
    QLabel* selection_;
    QPushButton* start_;
    QPushButton* add_;
    QPushButton* fromIssue_;
    /// 等工作樹的清單讀到才能開始 / Waits until the worktrees are known.
    std::optional<WorktreeStart> waiting_;
    QPushButton* openButton_;
    QPushButton* remove_;
    QPushButton* cleanUp_;
};

/// Git › Submodules…：列出 submodule 的狀態，可以更新到記錄的提交、開啟成專案
/// Git › Submodules…: lists the submodules' state to update them to the recorded commit or open them as a project.
class GitSubmodulesDialog final : public QDialog {
    Q_OBJECT

public:
    GitSubmodulesDialog(QWidget* parent, GitRepository* repository, OpenFolder open);

private:
    void refresh();
    void fill(const QList<GitSubmodule>& submodules);
    void updateButtons();
    void update(const QStringList& paths);
    void openCurrent();
    QString currentPath() const;

    GitRepository* repository_;
    OpenFolder open_;
    QTreeWidget* list_;
    QLabel* status_;
    QPushButton* update_;
    QPushButton* updateAll_;
    QPushButton* openButton_;
    bool busy_ = false;
};

/// 開啟對話框，已開啟時帶到前面 / Open the dialog, or bring the open one forward.
template <typename Dialog, typename Hooks>
Dialog* showGitDialog(QWidget* window, GitRepository* repository, const Hooks& open) {
    const auto existing = window->findChildren<Dialog*>(Qt::FindDirectChildrenOnly);
    Dialog* dialog = existing.isEmpty() ? new Dialog(window, repository, open) : existing.first();
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    return dialog;
}

}  // namespace je
