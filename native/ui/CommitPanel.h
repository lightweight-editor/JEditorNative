#pragma once

#include "core/GitParse.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>

class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class QWidget;

namespace je {

class GitRepository;

/// PyCharm 的 Commit 工具視窗：勾選要提交的變更檔案、寫訊息、提交（並推送）；也能還原、加入版本控制、
/// 加入 .gitignore，並在變基或合併進行中顯示繼續與中止。
/// PyCharm's Commit tool window: tick the changed files to commit, write a message, commit (and
/// push); also roll back, add to version control, add to .gitignore, and offer Continue and Abort
/// while a rebase or merge is in progress.
class CommitPanel : public QWidget {
    Q_OBJECT

public:
    CommitPanel(GitRepository* repository, QWidget* parent = nullptr);

    /// 提交前要先存檔，未存的修改才會一起提交 / Save everything before committing so unsaved edits are included.
    void setSaveAll(std::function<bool(std::function<void()>)> saveAll) { saveAll_ = std::move(saveAll); }
    void focusMessage();
    /// 勾選或取消「修改上一次提交」（Alt+M）/ Toggle "amend the last commit" (Alt+M).
    void toggleAmend();
    void showMessageHistory();

signals:
    void openFileRequested(const QString& absolutePath);
    void diffRequested(const QString& absolutePath);
    /// 提交成功且使用者選了「提交並推送」/ The commit succeeded and the user chose Commit and Push.
    void pushRequested();
    void message(const QString& text);

private:
    enum class Group { Changes, Unversioned, Conflicts };

    void buildUi();
    QWidget* buildOperationBar();
    QWidget* buildCommitRow();
    void rebuild();
    QTreeWidgetItem* addGroup(Group group, const QList<int>& indexes);
    void updateOperationBar();
    void onItemChanged(QTreeWidgetItem* item);
    void onActivated(QTreeWidgetItem* item);
    void showContextMenu(const QPoint& position);

    QList<GitFileStatus> entries(bool checkedOnly) const;
    QList<GitFileStatus> selectedEntries() const;
    void commit(bool push);
    void rememberMessage(const QString& text);
    void runCommit(const QStringList& paths, const QString& text, bool push);
    void rollback(const QList<GitFileStatus>& files);
    void addToVcs(const QList<GitFileStatus>& files);
    void addToGitignore(const QList<GitFileStatus>& files);
    void finishOperation(bool abort);

    GitRepository* repository_;
    std::function<bool(std::function<void()>)> saveAll_;
    QWidget* operationBar_ = nullptr;
    QLabel* operationLabel_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QPlainTextEdit* message_ = nullptr;
    QCheckBox* amend_ = nullptr;
    QPushButton* commitButton_ = nullptr;
    QPushButton* commitPushButton_ = nullptr;
    QList<GitFileStatus> files_;
    // 使用者自己勾或取消勾的檔案，重新整理後保留 / Files the user ticked or unticked, kept across refreshes.
    QHash<QString, bool> userChecks_;
    bool rebuilding_ = false;
};

}  // namespace je
