// MainWindow 的 Python 套件與位元組碼：Python Packages 工具視窗與 Show Python Bytecode。
// MainWindow's Python packages and bytecode: the Python Packages tool window and Show Python Bytecode.

#include "ui/MainWindow.h"

#include "ui/BytecodeViewer.h"
#include "ui/CodeEditor.h"
#include "ui/PythonPackagesPanel.h"

#include <QMenu>
#include <QPointer>
#include <QStatusBar>
#include <QTabWidget>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;

}  // namespace

void MainWindow::addPythonPackageActions(QMenu* view, QMenu* tools) {
    if (view != nullptr) {
        addAction(view, tr("Python Packages"), QKeySequence(), [this] { showPythonPackages(); });
    }
    addAction(tools, tr("Show Python Bytecode"), QKeySequence(), [this] { showPythonBytecode(); });
}

void MainWindow::showPythonPackages() {
    // 第一次打開才建立，平常不佔記憶體也不跑 pip / Created on first use, so it costs nothing and runs no pip until then.
    auto* panel = findChild<PythonPackagesPanel*>();
    if (panel == nullptr) {
        panel = new PythonPackagesPanel([this] { return projectInterpreter(); }, projectRoot_, {}, bottomTabs_);
        bottomTabs_->addTab(panel, tr("Python Packages"));
    }
    showBottomPanel(panel);
}

void MainWindow::showPythonBytecode() {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr || editor->languageId() != QLatin1String("python")) {
        statusBar()->showMessage(tr("Show Python Bytecode needs a Python file in the editor."), kStatusMessageMs);
        return;
    }
    // 視窗看的是編輯器目前的內容（含未存檔的修改）；編輯器關掉後 Refresh 只說明原因
    // The window shows the editor's current text, unsaved edits included; once the editor closes, Refresh only says so.
    const QPointer<CodeEditor> link = editor;
    auto* viewer = new BytecodeViewer([this] { return projectInterpreter(); },
                                      [link]() -> std::optional<BytecodeSource> {
                                          if (link == nullptr) {
                                              return std::nullopt;
                                          }
                                          const QString name = link->filePath().isEmpty() ? link->displayName() : link->filePath();
                                          return BytecodeSource{name, link->toPlainText()};
                                      },
                                      editor->font(), this);
    viewer->setAttribute(Qt::WA_DeleteOnClose);
    viewer->show();
    viewer->refresh();
}

}  // namespace je
