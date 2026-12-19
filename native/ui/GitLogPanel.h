#pragma once

#include "core/GitGraph.h"

#include <QList>
#include <QStringList>
#include <QWidget>

#include <atomic>
#include <memory>

class QComboBox;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class GitExtras;
class GitRepository;

/// PyCharm 的 Git Log 工具視窗（Alt+9）：提交清單與分支線、篩選、提交內容與變更的檔案、常用的提交操作。
/// 第一次顯示時才讀，每次讀一頁，捲到底再讀下一頁。
/// PyCharm's Git Log tool window (Alt+9): the commit list with branch lanes, filters, the commit's
/// details and changed files, and the usual commit operations. Nothing is read until it is first
/// shown, then one page at a time as the list scrolls to the end.
class GitLogPanel : public QWidget {
    Q_OBJECT

public:
    static constexpr int kPageSize = 500;
    /// 選取停下多久之後才讀提交內容；用方向鍵快速移動時不會每一列都啟動 git。
    /// How long the selection must rest before the commit details are read, so arrowing quickly through
    /// the list does not start git for every row.
    static constexpr int kDetailsDelayMs = 150;

    GitLogPanel(GitRepository* repository, GitExtras* extras, QWidget* parent = nullptr);

    /// 重新讀取（例如換專案、提交之後）；沒顯示過的面板只標記為過期。
    /// Read again (after a project switch or a commit, say); a panel never shown is only marked stale.
    void reload();

    const QList<GraphRow>& graphRows() const { return rows_; }
    const QList<GitLogCommit>& commits() const { return commits_; }

signals:
    void message(const QString& text);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void buildUi();
    void loadBranches();
    void loadPage();
    QStringList logArguments() const;
    void appendCommits(const QList<GitLogCommit>& commits);
    void scheduleDetails();
    void showDetails(QTreeWidgetItem* item);
    void showContextMenu(const QPoint& position);
    void runOnCommit(const QString& title, const QStringList& arguments);
    void rewordCommit(const QString& hash);
    void createBranchAt(const QString& hash);
    void resetTo(const QString& hash, const QString& mode);
    QString hashAt(QTreeWidgetItem* item) const;

    GitRepository* repository_;
    GitExtras* extras_;
    QComboBox* branch_ = nullptr;
    QLineEdit* text_ = nullptr;
    QLineEdit* author_ = nullptr;
    QLineEdit* path_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QPlainTextEdit* details_ = nullptr;
    QListWidget* files_ = nullptr;
    QTimer* filterTimer_ = nullptr;
    QTimer* detailsTimer_ = nullptr;
    // 最新一次讀取提交內容的編號，與工作執行緒共用：排隊中被取代的讀取不再執行 git
    // The number of the latest details request, shared with the worker: a superseded request still in the
    // queue skips its git calls.
    std::shared_ptr<std::atomic_int> detailsRequest_ = std::make_shared<std::atomic_int>(0);
    QList<GitLogCommit> commits_;
    QList<GraphRow> rows_;
    QStringList lanes_;
    bool stale_ = true;
    bool loadBranchesDone_ = false;
    bool loading_ = false;
    bool exhausted_ = false;
    int generation_ = 0;
};

}  // namespace je
