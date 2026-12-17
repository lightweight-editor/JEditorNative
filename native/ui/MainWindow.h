#pragma once

#include "core/LspTypes.h"
#include "ui/DebugSession.h"

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QString>
#include <QStringList>

#include <functional>

class QAction;
class QDockWidget;
class QFileSystemModel;
class QLabel;
class QMenu;
class QPlainTextEdit;
class QTabWidget;
class QTreeView;

namespace je {

class BreakpointStore;
class CodeEditor;
class DebugPanel;
class EditorLsp;
class FileIndex;
class FindBar;
class LocationsPanel;
class LspManager;
class ProblemsPanel;
class RunPanel;
class SearchPanel;

/// 主視窗：專案樹、編輯器分頁、下方工具面板與選單。
/// The main window: project tree, editor tabs, bottom tool panels and menus.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    /// 依命令列參數開啟：資料夾當專案、檔案在它所在的資料夾開；沒有參數時還原上次的工作階段。
    /// Open from the command line: a folder as the project, a file inside its folder; with no
    /// argument, restore the last session.
    void startWith(const QString& target);

    void openProject(const QString& root);
    CodeEditor* openFile(const QString& path);
    void openLocation(const QString& path, const LspPosition& position);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void createDocks();
    void createMenus();
    void createFileMenu();
    void createEditMenu();
    void createNavigateMenu();
    void createCodeMenus();
    void createRunMenu();
    void createViewMenu();
    void createHelpMenu();
    void createStatusBar();
    QAction* addAction(QMenu* menu, const QString& text, const QKeySequence& shortcut, const std::function<void()>& slot);
    /// 對目前分頁的編輯器或它的 LSP 呼叫一個方法 / Call a method on the current tab's editor or its LSP link.
    std::function<void()> onEditor(void (CodeEditor::*method)());
    std::function<void()> onLsp(void (EditorLsp::*method)());
    void showBottomPanel(QWidget* panel);

    CodeEditor* currentEditor() const;
    EditorLsp* currentLsp() const;
    CodeEditor* editorForPath(const QString& path) const;
    QList<CodeEditor*> editors() const;
    void onCurrentTabChanged();
    void updateTabTitle(CodeEditor* editor);
    void updateWindowTitle();

    bool saveEditor(CodeEditor* editor);
    bool saveAll();
    bool confirmClose(const QList<CodeEditor*>& editors);
    void closeTab(int index);
    void newFile();
    void openFileDialog();
    void openFolderDialog();

    void goToFile();
    void goToLine();
    void fileStructure();
    void recentFiles();
    void findAction();
    void runCurrentFile();
    void showUsages(const QString& title, const QList<LspLocation>& locations);
    void applyWorkspaceEdit(const QHash<QString, QList<LspTextEdit>>& edits);
    QString linePreview(const QString& path, int line, QHash<QString, QStringList>& cache) const;
    void appendLog(const QString& text);
    void updateMemoryLabel();

    void restoreLayout();
    void restoreSession();
    void saveSession();

    QString projectRoot_;
    QTabWidget* tabs_ = nullptr;
    FindBar* findBar_ = nullptr;
    QTreeView* projectTree_ = nullptr;
    QFileSystemModel* fileModel_ = nullptr;
    QDockWidget* projectDock_ = nullptr;
    QDockWidget* bottomDock_ = nullptr;
    QTabWidget* bottomTabs_ = nullptr;
    LspManager* lsp_ = nullptr;
    FileIndex* fileIndex_ = nullptr;
    ProblemsPanel* problems_ = nullptr;
    RunPanel* run_ = nullptr;
    SearchPanel* search_ = nullptr;
    LocationsPanel* usages_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QLabel* positionLabel_ = nullptr;
    QLabel* serverLabel_ = nullptr;
    QLabel* problemsLabel_ = nullptr;
    QLabel* memoryLabel_ = nullptr;
    QStringList recentFiles_;

    // 除錯（MainWindowDebug.cpp）/ Debugging (MainWindowDebug.cpp).
    void createDebugPanel();
    void createDebugActions(QMenu* runMenu);
    QString projectInterpreter() const;
    void debugCurrentFile();
    void startDebugging(const DebugLaunch& launch);
    void onDebugFinished(bool failedToStart);
    void installDebugpy(const DebugLaunch& launch);
    void showExecutionLine(const QString& path, int line);
    void updateDebugState();
    void loadBreakpoints();
    void saveBreakpoints();
    BreakpointStore* breakpoints_ = nullptr;
    DebugSession* debugSession_ = nullptr;
    DebugPanel* debugPanel_ = nullptr;
    DebugLaunch lastDebugLaunch_;
    QList<QAction*> pausedActions_;
    QAction* pauseAction_ = nullptr;
    QAction* stopDebugAction_ = nullptr;
    QString executionPath_;
    int executionLine_ = -1;
};

}  // namespace je
