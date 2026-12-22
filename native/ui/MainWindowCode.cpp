// MainWindow 的程式碼智慧部分：快速修正、參數提示、摺疊、多重游標、Structure 與 TODO 工具視窗。
// The code-intelligence part of MainWindow: quick fixes, parameter info, folding, multiple carets,
// and the Structure and TODO tool windows.

#include "ui/MainWindow.h"

#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/FoldingController.h"
#include "ui/LspManager.h"
#include "ui/MultiCursor.h"
#include "ui/StructurePanel.h"
#include "ui/TodoPanel.h"
#include "ui/ToolDock.h"
#include "ui/ToolWindows.h"
#include "ui/EndpointsPanel.h"

#include <QMenu>
#include <QPointer>
#include <QTabWidget>

namespace je {

void MainWindow::createCodeIntelligence() {
    structure_ = new StructurePanel(this);
    structureDock_ = new ToolDock(tr("Structure"), this);
    structureDock_->setObjectName("StructureDock");
    structureDock_->setWidget(structure_);
    addDockWidget(Qt::LeftDockWidgetArea, structureDock_);
    // 和 PyCharm 一樣與 Project 疊在同一側，預設顯示 Project
    // Stacked with Project on the same side as in PyCharm, with Project in front by default.
    tabifyDockWidget(projectDock_, structureDock_);
    projectDock_->raise();
    todo_ = new TodoPanel(fileIndex_, this);
    toolWindows_->addPanel(QStringLiteral("todo"), todo_, tr("TODO"));
    connect(todo_, &TodoPanel::locationActivated, this,
            [this](const QString& path, int line, int column) { openLocation(path, {line, column}); });
    // 伺服器執行快速修正的指令後，會要求套用編輯 / After running a quick-fix command the server asks for edits.
    connect(lsp_, &LspManager::workspaceEditRequested, this, &MainWindow::applyServerWorkspaceEdit);
}

void MainWindow::addCodeIntelligenceActions(QMenu* code) {
    code->addSeparator();
    addAction(code, tr("Show Intention Actions"), QKeySequence(Qt::ALT | Qt::Key_Return), [this] { showIntentionActions(); });
    createIntentionActions(code);
    addAction(code, tr("Parameter Info"), QKeySequence(Qt::CTRL | Qt::Key_P), onLsp(&EditorLsp::showSignatureHelp));
    QMenu* folding = code->addMenu(tr("Folding"));
    const auto onFolding = [this](void (FoldingController::*method)()) {
        return [this, method] {
            if (CodeEditor* editor = currentEditor()) {
                (editor->folding()->*method)();
            }
        };
    };
    // PyCharm 的鍵：Ctrl+= / Ctrl+- 與數字鍵盤的 + / -；加 Shift 是全部
    // PyCharm's keys: Ctrl+= / Ctrl+- and the keypad + / -; with Shift for everything.
    addAction(folding, tr("Expand"), QKeySequence(), onFolding(&FoldingController::unfoldAtCaret))
        ->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Equal), QKeySequence(QKeyCombination(Qt::ControlModifier | Qt::KeypadModifier, Qt::Key_Plus))});
    addAction(folding, tr("Collapse"), QKeySequence(), onFolding(&FoldingController::foldAtCaret))
        ->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Minus), QKeySequence(QKeyCombination(Qt::ControlModifier | Qt::KeypadModifier, Qt::Key_Minus))});
    addAction(folding, tr("Expand All"), QKeySequence(), onFolding(&FoldingController::unfoldAll))
        ->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Plus),
                        QKeySequence(QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier | Qt::KeypadModifier, Qt::Key_Plus))});
    addAction(folding, tr("Collapse All"), QKeySequence(), onFolding(&FoldingController::foldAll))
        ->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Minus),
                        QKeySequence(QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier | Qt::KeypadModifier, Qt::Key_Minus))});
}

void MainWindow::addCaretActions(QMenu* edit) {
    const auto onCarets = [this](void (MultiCursor::*method)()) {
        return [this, method] {
            if (CodeEditor* editor = currentEditor()) {
                (editor->multiCursor()->*method)();
            }
        };
    };
    edit->addSeparator();
    addAction(edit, tr("Add Selection for Next Occurrence"), QKeySequence(Qt::ALT | Qt::Key_J),
              onCarets(&MultiCursor::addNextOccurrence));
    addAction(edit, tr("Unselect Occurrence"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_J),
              onCarets(&MultiCursor::removeLastOccurrence));
    addAction(edit, tr("Select All Occurrences"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_J),
              onCarets(&MultiCursor::selectAllOccurrences));
}

void MainWindow::addCodeToolWindowActions(QMenu* view) {
    QAction* structureToggle = structureDock_->toggleViewAction();
    structureToggle->setShortcut(QKeySequence(Qt::ALT | Qt::Key_7));
    view->addAction(structureToggle);
    toolWindows_->link(QStringLiteral("todo"), addAction(view, tr("TODO"), QKeySequence(), [this] { showBottomPanel(todo_); }));
    // 第一次打開才建立，平常不佔記憶體 / Created on first use, so it costs nothing until then.
    QAction* endpoints = addAction(view, tr("Endpoints"), QKeySequence(), [this] {
        auto* panel = findChild<EndpointsPanel*>();
        if (!panel) {
            panel = new EndpointsPanel(fileIndex_, [this] { return editors(); }, bottomTabs_);
            toolWindows_->addPanel(QStringLiteral("endpoints"), panel, tr("Endpoints"));
            connect(panel, &EndpointsPanel::locationActivated, this,
                    [this](const QString& path, int line, int column) { openLocation(path, {line, column}); });
        }
        showBottomPanel(panel);
    });
    toolWindows_->link(QStringLiteral("endpoints"), endpoints);
}

void MainWindow::attachEditorIntelligence(CodeEditor* editor, EditorLsp* lsp) {
    // Python 用語法樹摺疊；其他語言有伺服器就問伺服器，沒有就依縮排
    // Python folds by its syntax tree; other languages ask the server when there is one, otherwise indentation.
    const QPointer<EditorLsp> link = lsp;
    editor->folding()->setRangeProvider([link](std::function<void(const QList<FoldRange>&)> deliver) {
        if (link == nullptr || !link->canFold()) {
            return false;
        }
        link->requestFoldingRanges(std::move(deliver));
        return true;
    });
    connect(editor, &CodeEditor::saved, todo_, &TodoPanel::markStale);
    connect(editor, &CodeEditor::saved, this, [this, editor] {
        if (auto* endpoints = findChild<EndpointsPanel*>()) {
            endpoints->markStale();
        }
        uploadOnSave(editor->filePath());
    });
}

}  // namespace je
