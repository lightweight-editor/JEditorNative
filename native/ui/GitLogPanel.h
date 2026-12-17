#pragma once

#include "core/GitGraph.h"

#include <QList>
#include <QStringList>
#include <QWidget>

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
