// MainWindow 的編輯工具接線（EditingTools 本身在自己的檔案）/ Wiring for the editing tools (EditingTools lives on its own).

#include "ui/MainWindow.h"

#include "ui/CodeEditor.h"
#include "ui/EditingTools.h"

namespace je {

void MainWindow::createEditingTools() {
    EditingTools::Hooks hooks;
    hooks.currentEditor = [this] { return currentEditor(); };
    hooks.editors = [this] { return editors(); };
    hooks.saveEditor = [this](CodeEditor* editor) { return saveEditor(editor); };
    hooks.openFile = [this](const QString& path) { openFile(path); };
    hooks.openProject = [this](const QString& root) { requestOpenProject(root); };
    hooks.projectRoot = [this] { return projectRoot_; };
    editing_ = new EditingTools(this, std::move(hooks));
}

}  // namespace je
