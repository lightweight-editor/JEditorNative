#pragma once

#include "core/ProjectLayout.h"

#include <QString>
#include <QStringList>
#include <QTreeView>

#include <functional>

class QComboBox;
class QMenu;

namespace je {

class ProjectModel;
struct ProjectFileChange;
struct ProjectFileResult;

/// 專案樹：檔案系統模型用到時才建立，右鍵選單提供 PyCharm 專案視窗常用的檔案操作。
/// The project tree: the file system model is created on first use, and the context menu offers the
/// file operations people use most in PyCharm's Project tool window.
class ProjectView : public QTreeView {
    Q_OBJECT

public:
    explicit ProjectView(QWidget* parent = nullptr);
    ~ProjectView() override;

    /// 外部目錄切換器與樹共用同一個面板 / The external-root selector and tree share one dock panel.
    QWidget* createPanel();
    void setProject(const ProjectLayout& project);
    QString root() const { return project_.root(); }
    QStringList excluded() const { return project_.excluded(); }

    /// 在樹裡選取並顯示某個檔案（PyCharm 的 Select Opened File）/ Select and reveal a file in the tree.
    void selectPath(const QString& path);

    /// 右鍵選單開啟前呼叫，讓外掛加上新檔範本與指令 / Called before the context menu opens, so plugins can add templates and commands.
    void setMenuExtender(std::function<void(QMenu*, const QString& path)> extender) { menuExtender_ = std::move(extender); }

    /// 在檔案總管裡顯示 / Show a path in the system file manager.
    static void revealInFileManager(const QString& path);

signals:
    void fileActivated(const QString& path);
    void fileCreated(const QString& path, const QByteArray& content);
    void splitOpenRequested(const QString& path);
    void runRequested(const QString& path);
    /// 用 pytest 跑這個測試檔或資料夾 / Run pytest on this test file or folder.
    void testsRequested(const QString& path);
    void terminalRequested(const QString& directory);
    void copyPathRequested(const QString& path);
    /// 本機歷史（PyCharm 的 Local History › Show History）/ Local History (PyCharm's Local History › Show History).
    void localHistoryRequested(const QString& path);
    void layoutEdited(const ProjectLayout& project);
    /// 檔案或資料夾改名（或移動）/ A file or folder was renamed or moved.
    void pathRenamed(const QString& oldPath, const QString& newPath);
    void pathDeleted(const QString& path);
    void reindexRequested();
    void message(const QString& text);
    /// 重構要求："copy"、"to_module"、"to_package"、"rename_module"、"move_module"、"safe_delete" / A refactoring request.
    void refactorRequested(const QString& kind, const QString& path);

protected:
    void contextMenuEvent(QContextMenuEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool event(QEvent* event) override;

private:
    QString pathAt(const QModelIndex& index) const;
    QString selectedPath() const;
    QString directoryFor(const QString& path) const;
    void addCreateActions(QMenu* menu, const QString& directory);
    void addPathActions(QMenu* menu, const QString& path, bool direct);
    bool directPath(const QModelIndex& index) const;
    void addRefactorActions(QMenu* menu, const QString& path);
    bool handleRefactorKey(QKeyEvent* event, const QString& path);
    static bool isPythonModule(const QString& path);
    void createFile(const QString& directory, const QString& suffix);
    void createDirectory(const QString& directory);
    QByteArray initialContent(const QString& path) const;
    void renamePath(const QString& path);
    void deletePath(const QString& path);
    void addFolderActions(QMenu* menu, const QString& path);
    void browseRoot();
    void submit(ProjectFileChange change);
    void onChanged(const ProjectFileChange& change, const ProjectFileResult& result);
    Q_SIGNAL void leavingProject();

    ProjectModel* model_ = nullptr;
    QComboBox* roots_ = nullptr;
    ProjectLayout project_;
    std::function<void(QMenu*, const QString&)> menuExtender_;
};

}  // namespace je
