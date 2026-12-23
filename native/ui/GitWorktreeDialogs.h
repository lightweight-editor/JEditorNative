#pragma once

#include "core/GitWorktrees.h"

#include <QDialog>
#include <QPointer>
#include <QStringList>

#include <functional>

class QLabel;
class QPushButton;
class QTreeWidget;

namespace je {

class GitRepository;

/// 開啟一個資料夾當專案，由主視窗問要用哪個視窗 / Open a folder as a project; the main window asks which window to use.
using OpenFolder = std::function<void(const QString& path)>;

/// Git › Worktrees…：列出工作樹，可以新增、開啟與移除。每個工作樹是同一個倉庫的另一個資料夾，簽出另一個分支。
/// Git › Worktrees…: lists the worktrees to add, open and remove. Each is another folder of the same repository with
/// another branch checked out.
class GitWorktreesDialog final : public QDialog {
    Q_OBJECT

public:
    GitWorktreesDialog(QWidget* parent, GitRepository* repository, OpenFolder open);

private:
    void refresh();
    void fill(const QList<GitWorktree>& worktrees);
    void updateButtons();
    const GitWorktree* current() const;
    void addWorktree();
    void askNewWorktree(const QStringList& branches, const QStringList& starts);
    void openCurrent();
    void removeCurrent();
    void confirmRemoval(const GitWorktree& worktree, bool changed);

    GitRepository* repository_;
    OpenFolder open_;
    QList<GitWorktree> worktrees_;
    QTreeWidget* list_;
    QPushButton* add_;
    QPushButton* openButton_;
    QPushButton* remove_;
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
template <typename Dialog>
Dialog* showGitDialog(QWidget* window, GitRepository* repository, const OpenFolder& open) {
    const auto existing = window->findChildren<Dialog*>(Qt::FindDirectChildrenOnly);
    Dialog* dialog = existing.isEmpty() ? new Dialog(window, repository, open) : existing.first();
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
    return dialog;
}

}  // namespace je
