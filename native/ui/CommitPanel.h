#pragma once

#include "core/ChangeLists.h"
#include "core/GitCommit.h"

#include <QWidget>

#include <functional>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QToolButton;
class QTreeView;

namespace je {

class ChangeTreeModel;
class GitRepository;

/// 清單與 Git 暫存區分開。只有明確選擇提交或暫存才改動 Git。
/// Keep local lists separate from staging. Only explicit commit and stage actions write to Git.
class CommitPanel : public QWidget {
    Q_OBJECT

public:
    CommitPanel(GitRepository* repository, QWidget* parent = nullptr);

    void setSaveAll(std::function<bool(std::function<void()>)> saveAll) { saveAll_ = std::move(saveAll); }
    void focusMessage();
    void toggleAmend();
    void showMessageHistory();
    void stageFile(const QString& relativePath);
    void moveChangedLines(const QString& path, int firstLine = -1, int lastLine = -1);
    /// 擱置選取的檔案（沒有選取時擱置勾選的檔案）/ Shelve the selected files, or the checked ones when none is selected.
    void shelveSelection();

signals:
    void openFileRequested(const QString& absolutePath);
    void diffRequested(const QString& absolutePath);
    void pushRequested();
    void message(const QString& text);
    /// 提交被擋下，例如倉庫的 hook 不通過；forAgent 是可以交給代理的說明
    /// The commit was refused, by a hook of the repository for example. forAgent is a description that an agent can work with.
    void rejected(const QString& output, const QString& forAgent);
    /// 解決合併衝突：路徑為空時開啟衝突清單 / Resolve merge conflicts; an empty path opens the conflict list.
    void resolveRequested(const QString& relativePath);
    /// 要擱置這些檔案；名稱是建議的擱置名稱 / Shelve these files; name is the suggested shelf name.
    void shelveRequested(const QList<GitFileStatus>& files, const QString& name);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void buildUi();
    QWidget* buildOperationBar();
    QWidget* buildCommitRow();
    QWidget* buildListBar();
    void buildOptions();
    void resetProject();
    void rebuild();
    void refreshNames(const QString& selected);
    void updateControls();
    void updateOperationBar();
    void onActivated(const QModelIndex& index);
    void showContextMenu(const QPoint& position);
    void saveLists();
    void switchDraft(const QString& key);
    void activateList();
    void editList(bool create);
    void deleteList();
    void moveSelection(bool wholeFile = false);
    void showHunks(const GitPatch& patch, int firstLine, int lastLine);
    void showOptions();
    QString visibleList() const;
    bool canOperate() const;

    QList<GitFileStatus> selectedEntries() const;
    QList<GitSelection> selections(bool checkedOnly) const;
    GitCommitRequest request(bool stageOnly) const;
    void commit(bool push, bool stageOnly = false);
    void submit(const GitCommitRequest& pending, bool push);
    void completed(const GitCommitRequest& request, const GitCommitResult& result, bool push);
    void rememberMessage(const QString& text);
    void rollback(const QList<GitFileStatus>& files);
    void shelvePaths(const QStringList& paths);
    void addToVcs(const QList<GitFileStatus>& files);
    void addToGitignore(const QList<GitFileStatus>& files);
    void finishOperation(bool abort);

    GitRepository* repository_;
    std::function<bool(std::function<void()>)> saveAll_;
    QWidget* operationBar_ = nullptr;
    QLabel* operationLabel_ = nullptr;
    // 合併衝突時才顯示 Resolve…，有進行中的操作才顯示 Continue／Abort
    // Resolve… shows only with merge conflicts, Continue/Abort only with an operation in progress.
    QPushButton* resolveButton_ = nullptr;
    QPushButton* continueButton_ = nullptr;
    // 變基、cherry-pick、revert 可略過目前的提交 / A rebase, cherry-pick or revert can skip the current commit.
    QPushButton* skipButton_ = nullptr;
    QPushButton* abortButton_ = nullptr;
    QComboBox* list_ = nullptr;
    QLineEdit* filter_ = nullptr;
    QToolButton* listActions_ = nullptr;
    QToolButton* options_ = nullptr;
    QAction* directories_ = nullptr;
    QAction* modules_ = nullptr;
    QAction* unversioned_ = nullptr;
    QAction* signOff_ = nullptr;
    QTreeView* tree_ = nullptr;
    ChangeTreeModel* model_ = nullptr;
    QPlainTextEdit* message_ = nullptr;
    QCheckBox* amend_ = nullptr;
    QPushButton* commitButton_ = nullptr;
    QToolButton* commitOptions_ = nullptr;
    ChangeLists lists_;
    QHash<QString, QString> drafts_;
    QString draftKey_;
    std::function<void()> afterRebuild_;
    int revision_ = 0;
    bool loaded_ = false;
    bool rebuilding_ = false;
    bool checksChanged_ = false;
    bool running_ = false;
};

}  // namespace je
