// MainWindow 的導覽動作接線（NavigationActions 本身在自己的檔案）。
// Wiring for the navigation actions (NavigationActions lives on its own).

#include "ui/MainWindow.h"

#include "core/Interpreter.h"
#include "ui/CodeEditor.h"
#include "ui/EditingTools.h"
#include "ui/EditorLsp.h"
#include "ui/EditorSplit.h"
#include "ui/GitIntegration.h"
#include "ui/MarkdownPane.h"
#include "ui/NavigationActions.h"
#include "ui/ProjectView.h"
#include "ui/SearchPanel.h"
#include "ui/TerminalPanel.h"
#include "ui/ToolDock.h"
#include "ui/ToolWindows.h"

#include <QDockWidget>
#include <QFileInfo>
#include <QMenu>
#include <QMenuBar>
#include <QTabWidget>

namespace je {

namespace {

// 選單裡所有可執行的動作，給 Search Everywhere 的 Actions 分頁 / Every runnable menu action, for Search Everywhere.
void collectMenuActions(const QList<QAction*>& actions, QList<QAction*>& result) {
    for (QAction* action : actions) {
        if (QMenu* menu = action->menu()) {
            collectMenuActions(menu->actions(), result);
        } else if (!action->isSeparator() && !action->text().isEmpty() && action->isEnabled()) {
            result.append(action);
        }
    }
}

}  // namespace

void MainWindow::createNavigationActions() {
    NavigationActions::Hooks hooks;
    hooks.currentEditor = [this] { return currentEditor(); };
    hooks.editors = [this] { return editors(); };
    hooks.lspFor = [](CodeEditor* editor) { return editor->findChild<EditorLsp*>(QString(), Qt::FindDirectChildrenOnly); };
    hooks.openFile = [this](const QString& path) { return openFile(path); };
    hooks.openInSplit = [this](const QString& path) -> CodeEditor* {
        if (CodeEditor* editor = openFile(path)) {
            return split_->openView(editor, split_->isSplit() ? split_->orientation() : Qt::Horizontal);
        }
        return nullptr;
    };
    hooks.openLocation = [this](const QString& path, const LspPosition& position) { openLocation(path, position); };
    hooks.projectRoot = [this] { return projectRoot_; };
    hooks.fileIndex = [this] { return fileIndex_; };
    hooks.recentFiles = [this] { return recentFiles_; };
    hooks.menuActions = [this] {
        QList<QAction*> actions;
        collectMenuActions(menuBar()->actions(), actions);
        return actions;
    };
    hooks.showPanel = [this](QWidget* panel) {
        if (!toolWindows_->owns(panel)) {
            toolWindows_->addPanel(QStringLiteral("hierarchy"), panel, tr("Hierarchy"));
        }
        showToolPanel(panel);
    };
    hooks.selectInProject = [this](const QString& path) {
        projectDock_->show();
        projectDock_->raise();
        projectTree_->selectPath(path);
        projectTree_->setFocus();
    };
    hooks.openTerminalAt = [this](const QString& directory) {
        showToolPanel(terminal_);
        const auto isFile = [](const QString& path) { return QFileInfo(path).isFile(); };
        terminal_->openShell(directory, activatedEnvironment(QProcessEnvironment::systemEnvironment(), projectRoot_, isFile));
    };
    hooks.showCommitPanel = [this] { git_->showCommitPanel(); };
    hooks.closeEditor = [this](CodeEditor* editor) { closeTab(tabs_->indexOf(MarkdownPane::pageFor(editor))); };
    hooks.recordPlace = [this] { recordCurrentPlace(); };
    hooks.bookmarks = [this] { return editing_->bookmarks(); };
    hooks.places = [this] { return placesToGo(); };
    hooks.findPlaces = [this](QObject* context, const std::function<void()>& found) { findPlacesToGo(context, found); };
    navigation_ = new NavigationActions(this, std::move(hooks));
    // Replace in Files 透過開著的編輯器改檔，保留它們的復原紀錄 / Replace in Files edits open files through their editors.
    search_->setEditorLookup([this](const QString& path) { return editorForPath(path); });
    connect(tabs_, &QTabWidget::currentChanged, search_, &SearchPanel::checkOpenFiles);
    search_->setOpenFiles([this] {
        QStringList paths;
        for (CodeEditor* editor : editors()) {
            paths.append(editor->filePath());
        }
        return paths;
    });
}

}  // namespace je
