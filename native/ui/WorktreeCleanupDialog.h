#pragma once

#include "core/WorktreeCleanup.h"

#include <QDialog>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>

class QCheckBox;
class QLabel;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class GitRepository;

/// PR 的編號、狀態與檢查結果，例如「#12 已合併」/ The number, state and checks of a pull request, such as "#12 merged".
QString requestText(const BranchRequest& request, Forge forge);
bool hasFailedChecks(const BranchRequest& request);

/// 工作樹 › 整理…：列出工作已經合併、沒有未提交修改的工作樹，勾選的一次移除。其他的說明為什麼留著。
/// Worktrees › Clean Up…: lists the worktrees whose work is merged and that hold nothing uncommitted, and removes the ticked ones at once. The
/// others say why they stay.
class WorktreeCleanupDialog final : public QDialog {
    Q_OBJECT

public:
    /// 不找安裝的 gh 或 glab，測試用 / Instead of the installed gh or glab, for tests.
    struct Options {
        QList<GitWorktree> worktrees;
        std::optional<RequestClient> client;
    };

    WorktreeCleanupDialog(GitRepository* repository, Options options, QWidget* parent = nullptr);
    ~WorktreeCleanupDialog() override;

signals:
    void removed();

private:
    struct Row {
        GitWorktree worktree;
        std::optional<BranchRequest> request;
        Forge forge = Forge::GitHub;
        WorktreeVerdict verdict;
    };
    struct Result {
        QStringList log;
        QStringList failed;
        QHash<QString, QString> kept;
        QStringList keptBranches;
        /// 移除了的資料夾，以 pathKey 表示 / The folders that were removed, as pathKey.
        QSet<QString> gone;
        qint64 bytes = 0;
    };

    void refresh();
    void read();
    void addRow(const Row& row);
    QString reason(const Row& row) const;
    void updateButton();
    void removeChecked();
    /// 在工作執行緒上跑 / Runs on a worker.
    static void removeRows(const GitContext& git, const QList<Row>& rows, bool branches, Result& result);
    void updateRows(const Result& result);
    void showResult(const Result& result);
    QList<Row> checked() const;

    GitRepository* repository_;
    QList<GitWorktree> worktrees_;
    std::optional<RequestClient> client_;
    QList<Row> rows_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    bool reading_ = true;
    bool removing_ = false;
    bool refreshed_ = false;
    QLabel* status_;
    QTreeWidget* list_;
    QCheckBox* branches_;
    QPushButton* refresh_;
    QPushButton* remove_;
};

}  // namespace je
