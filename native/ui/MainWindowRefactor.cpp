// MainWindow 與重構、程式碼整理功能的連接（RefactorIntegration）。
// How MainWindow connects to the refactoring and clean-up features (RefactorIntegration).

#include "ui/MainWindow.h"

#include "core/FileIndex.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/ProblemsPanel.h"
#include "ui/NotebookWindow.h"
#include "ui/ProjectView.h"
#include "ui/RefactorIntegration.h"

#include <QStatusBar>
#include <QTabWidget>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;

}  // namespace

void MainWindow::createRefactoring() {
    RefactorIntegration::Hooks hooks;
    hooks.currentEditor = [this] { return currentEditor(); };
    hooks.lspFor = [](CodeEditor* editor) { return editor->findChild<EditorLsp*>(QString(), Qt::FindDirectChildrenOnly); };
    hooks.editorForPath = [this](const QString& path) { return editorForPath(path); };
    hooks.applyEdits = [this](const WorkspaceEdits& edits, WorkspaceEditReply reply) {
        applyServerWorkspaceEdit(edits, std::move(reply));
    };
    hooks.saveAll = [this](std::function<void()> resume) { return saveAll(std::move(resume)); };
    hooks.editors = [this] { return editors(); };
    hooks.interpreter = [this] { return projectInterpreter(); };
    hooks.projectRoot = [this] { return projectRoot_; };
    hooks.fileIndex = fileIndex_;
    hooks.excludedFolders = [this] { return projectTree_->excluded(); };
    hooks.pathRenamed = [this](const QString& oldPath, const QString& newPath) { onPathRenamed(oldPath, newPath); };
    hooks.pathDeleted = [this](const QString& path) { onPathDeleted(path); };
    hooks.openFile = [this](const QString& path) { openFile(path); };
    hooks.showUsages = [this](const QString& title, const QList<LspLocation>& locations) { showUsages(title, locations); };
    hooks.showInspection = [this](const ProblemsByFile& problems, const QStringList& notes) {
        problems_->setInspectionResults(problems, notes);
        showBottomPanel(problems_);
    };
    refactor_ = new RefactorIntegration(this, hooks);
    connect(refactor_, &RefactorIntegration::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
    connect(refactor_, &RefactorIntegration::log, this, &MainWindow::appendLog);
    connect(projectTree_, &ProjectView::refactorRequested, refactor_, &RefactorIntegration::onProjectTreeRequest);
    connect(problems_, &ProblemsPanel::inspectRequested, refactor_, &RefactorIntegration::inspectCode);
    connect(problems_, &ProblemsPanel::stopInspectionRequested, refactor_, &RefactorIntegration::cancelInspection);
    connect(refactor_, &RefactorIntegration::inspectionRunning, this, [this](bool running) {
        problems_->setInspectionRunning(running);
        if (running) {
            showBottomPanel(problems_);
        }
    });
    connect(problems_, &ProblemsPanel::notebookLocationActivated, this, [this](const QString& path, int cell, int line, int column) {
        NotebookWindow::open(path, projectInterpreter())->goToCell(cell, line, column);
    });
    connect(fileIndex_, &FileIndex::projectChanged, refactor_, &RefactorIntegration::cancelInspection);
    connect(fileIndex_, &FileIndex::projectChanged, problems_, &ProblemsPanel::resetInspection);
    // Problems 的「目前檔案」範圍跟著分頁走 / The Problems panel's Current File scope follows the tabs.
    connect(tabs_, &QTabWidget::currentChanged, this, [this] {
        problems_->setCurrentFile(currentEditor() != nullptr ? currentEditor()->filePath() : QString());
    });
}

}  // namespace je
