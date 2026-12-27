// MainWindow 的 Python 套件與位元組碼：Python Packages 工具視窗、套件需求檢查、Sync Python Requirements 與
// Show Python Bytecode。
// MainWindow's Python packages and bytecode: the Python Packages tool window, the package requirements check, Sync
// Python Requirements and Show Python Bytecode.

#include "ui/MainWindow.h"

#include "core/FileIndex.h"
#include "ui/BytecodeViewer.h"
#include "ui/PythonDiscovery.h"
#include "ui/CodeEditor.h"
#include "ui/EditorSplit.h"
#include "ui/PythonPackagesPanel.h"
#include "ui/RequirementsInspector.h"
#include "ui/ToolWindows.h"

#include <QMenu>
#include <QPointer>
#include <QStatusBar>
#include <QTabWidget>
#include <QVBoxLayout>

#include <utility>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;

}  // namespace

void MainWindow::addPythonPackageActions(QMenu* view, QMenu* tools) {
    if (view != nullptr) {
        addAction(view, tr("Python Packages"), QKeySequence(), [this] { showPythonPackages(); });
    }
    addAction(tools, tr("Show Python Bytecode"), QKeySequence(), [this] { showPythonBytecode(); });
    // 需求檔的檢查跟著目前的分頁；橫幅放在編輯區上方，平常隱藏
    // The requirements check follows the current tab; its banner sits above the editor area, hidden until needed.
    RequirementsInspector::Hooks hooks;
    hooks.projectRoot = [this] { return projectRoot_; };
    hooks.interpreter = [this] { return projectInterpreter(); };
    hooks.currentEditor = [this] { return currentEditor(); };
    hooks.editorForPath = [this](const QString& path) { return editorForPath(path); };
    hooks.openFile = [this](const QString& path) { openFile(path); };
    hooks.log = [this](const QString& text) { appendLog(text); };
    hooks.status = [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); };
    auto* requirements = new RequirementsInspector(std::move(hooks), lsp_, centralWidget(), this);
    if (auto* central = qobject_cast<QVBoxLayout*>(centralWidget()->layout())) {
        central->insertWidget(0, requirements->banner());
    }
    // 以視窗為接收者：視窗解構時先切斷這些連線，關閉中的分頁不會再呼叫回來
    // The window is the receiver, so its destructor cuts these first and tabs being torn down never call back.
    const auto follow = [requirements] { requirements->editorChanged(); };
    connect(tabs_, &QTabWidget::currentChanged, this, follow);
    if (split_ != nullptr) {
        connect(split_, &EditorSplitGroups::activeChanged, this, follow);
    }
    addAction(tools, tr("Sync Python Requirements…"), QKeySequence(), [this, requirements] { requirements->syncRequirements(this); });
}

void MainWindow::showPythonPackages() {
    // 第一次打開才建立，平常不佔記憶體也不跑 pip / Created on first use, so it costs nothing and runs no pip until then.
    auto* panel = findChild<PythonPackagesPanel*>();
    if (panel == nullptr) {
        panel = new PythonPackagesPanel([this] { return projectInterpreter(); }, projectRoot_, {}, bottomTabs_);
        const auto sync = [this, panel] { panel->syncEnvironment(projectRoot_); };
        connect(fileIndex_, &FileIndex::projectChanged, panel, sync);
        connect(&PythonDiscovery::instance(), &PythonDiscovery::updated, panel, sync);
        toolWindows_->addPanel(QStringLiteral("packages"), panel, tr("Python Packages"));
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
