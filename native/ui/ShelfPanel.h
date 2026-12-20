#pragma once

#include "core/GitShelf.h"

#include <QWidget>

#include <functional>

class QAction;
class QTreeWidget;

namespace je {

class GitRepository;

/// Commit 工具視窗的 Shelf 分頁（PyCharm 的 Shelve Changes）：擱置的修補檔清單，可取回、看差異、改名或刪除。
/// The Shelf tab of the Commit tool window (PyCharm's Shelve Changes): the shelved patches, to
/// unshelve, diff, rename or delete. Every git command runs on the repository's write lane and every
/// file read or write on a worker.
class ShelfPanel : public QWidget {
    Q_OBJECT

public:
    explicit ShelfPanel(GitRepository* repository, QWidget* parent = nullptr);

    void setSaveAll(std::function<bool(std::function<void()>)> saveAll) { saveAll_ = std::move(saveAll); }
    /// 問名稱後擱置這些檔案的變更並把它們還原 / Ask for a name, then shelve these files' changes and revert them.
    void shelve(const QList<GitFileStatus>& files, const QString& suggestedName);
    void refresh();

signals:
    void message(const QString& text);
    /// 新的擱置已存好 / A new shelf was saved.
    void shelved();

private:
    QWidget* buildButtons();
    QString directory() const;
    void populate(const QList<ShelfEntry>& shelves);
    const ShelfEntry* currentShelf() const;
    QString currentFile() const;
    void updateButtons();
    void setRunning(bool running);
    void showContextMenu(const QPoint& position);
    void unshelveSelected();
    void unshelveEntry(const ShelfEntry& entry);
    void showSelectedDiff();
    void renameSelected();
    void deleteSelected();

    GitRepository* repository_;
    std::function<bool(std::function<void()>)> saveAll_;
    QTreeWidget* tree_ = nullptr;
    QAction* unshelve_ = nullptr;
    QAction* diff_ = nullptr;
    QAction* rename_ = nullptr;
    QAction* delete_ = nullptr;
    QAction* removeApplied_ = nullptr;
    QList<ShelfEntry> shelves_;
    int revision_ = 0;
    bool running_ = false;
};

}  // namespace je
