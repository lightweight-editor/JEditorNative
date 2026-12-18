#include "core/BreakpointStore.h"
#include "core/Interpreter.h"
#include "core/JavaScriptDebug.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/DebugPanel.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QStandardPaths>
#include <QStatusBar>

namespace je {

namespace {

constexpr int kDebugMessageMs = 5000;

// 直譯器旁邊有沒有 pip（虛擬環境放在同一層，正式安裝放在 Scripts）
// Whether the interpreter has pip next to it (beside it in a venv, under Scripts in an installation).
bool hasPip(const QString& python) {
    const QDir dir = QFileInfo(python).dir();
    for (const char* candidate : {"pip.exe", "pip", "Scripts/pip.exe"}) {
        if (QFileInfo::exists(dir.filePath(QString::fromLatin1(candidate)))) {
            return true;
        }
    }
    return false;
}

}  // namespace

void MainWindow::createDebugPanel() {
    breakpoints_ = new BreakpointStore(this);
    debugSession_ = new DebugSession(breakpoints_, this);
    debugPanel_ = new DebugPanel(debugSession_, this, fileIndex_);
    connect(debugPanel_, &DebugPanel::message, this, [this](const QString& text) {
        statusBar()->showMessage(text, kDebugMessageMs);
    });
    connect(debugSession_, &DebugSession::locationReached, this, &MainWindow::showExecutionLine);
    connect(debugSession_, &DebugSession::finished, this, &MainWindow::onDebugFinished);
    connect(debugSession_, &DebugSession::stateChanged, this, &MainWindow::updateDebugState);
}

void MainWindow::createDebugActions(QMenu* runMenu) {
    runMenu->addSeparator();
    addJavaScriptDebugActions(runMenu);
    addAction(runMenu, tr("Toggle Line Breakpoint"), QKeySequence(Qt::CTRL | Qt::Key_F8), onEditor(&CodeEditor::toggleBreakpoint));
    // 逐步執行的動作只在暫停時啟用，所以 F7、F8 平常不會被攔下來
    // Stepping actions are enabled only while paused, so F7 and F8 are not taken otherwise.
    const auto onSession = [this](void (DebugSession::*method)()) { return [this, method] { (debugSession_->*method)(); }; };
    QAction* resume = addAction(runMenu, tr("Resume Program"), QKeySequence(Qt::Key_F9), onSession(&DebugSession::resume));
    pauseAction_ = addAction(runMenu, tr("Pause Program"), QKeySequence(), onSession(&DebugSession::pause));
    QAction* stepOver = addAction(runMenu, tr("Step Over"), QKeySequence(Qt::Key_F8), onSession(&DebugSession::stepOver));
    QAction* stepInto = addAction(runMenu, tr("Step Into"), QKeySequence(Qt::Key_F7), onSession(&DebugSession::stepInto));
    QAction* stepOut = addAction(runMenu, tr("Step Out"), QKeySequence(Qt::SHIFT | Qt::Key_F8), onSession(&DebugSession::stepOut));
    QAction* runToCursor = addAction(runMenu, tr("Run to Cursor"), QKeySequence(Qt::ALT | Qt::Key_F9), [this] {
        if (CodeEditor* editor = currentEditor()) {
            debugSession_->runToLine(editor->filePath(), editor->textCursor().blockNumber());
        }
    });
    QAction* evaluate = addAction(runMenu, tr("Evaluate Expression…"), QKeySequence(Qt::ALT | Qt::Key_F8), [this] {
        showBottomPanel(debugPanel_);
        debugPanel_->focusConsole(currentEditor() != nullptr ? currentEditor()->textCursor().selectedText() : QString());
    });
    // 工具列的停止鍵不帶快捷鍵：Ctrl+F2 已經是 Run 選單的停止，會一起停掉除錯
    // The toolbar's stop has no shortcut: Ctrl+F2 is already the Run menu's Stop, which ends debugging too.
    stopDebugAction_ = new QAction(tr("Stop"), this);
    stopDebugAction_->setToolTip(tr("Stop debugging (Ctrl+F2)"));
    connect(stopDebugAction_, &QAction::triggered, debugSession_, &DebugSession::stop);
    pausedActions_ = {resume, stepOver, stepInto, stepOut, runToCursor, evaluate};
    for (QAction* action : {resume, pauseAction_, stepOver, stepInto, stepOut, runToCursor, stopDebugAction_}) {
        if (!action->shortcut().isEmpty()) {
            action->setToolTip(QStringLiteral("%1 (%2)").arg(action->text(), action->shortcut().toString(QKeySequence::NativeText)));
        }
        debugPanel_->addToolbarAction(action);
    }
    updateDebugState();
}

void MainWindow::updateDebugState() {
    const bool paused = debugSession_->isPaused();
    for (QAction* action : pausedActions_) {
        action->setEnabled(paused);
    }
    if (pauseAction_ != nullptr) {
        pauseAction_->setEnabled(debugSession_->state() == DebugSession::State::Running);
        stopDebugAction_->setEnabled(debugSession_->isActive());
    }
    if (!paused) {
        // 程式繼續或結束後，舊的執行位置不再有意義 / Once running or finished, the old execution line means nothing.
        executionPath_.clear();
        executionLine_ = -1;
        for (CodeEditor* editor : editors()) {
            editor->setExecutionLine(-1);
        }
    }
}

void MainWindow::debugCurrentFile() {
    CodeEditor* editor = currentEditor();
    const bool node = editor && isJavaScriptFile(editor->filePath());
    if (!editor || (!node && editor->languageId() != "python")) {
        statusBar()->showMessage(tr("Open a Python or JavaScript file to debug it"), kDebugMessageMs);
        return;
    }
    if (!saveAll([this, target = QPointer<CodeEditor>(editor)] {
            if (target && currentEditor() == target) {
                debugCurrentFile();
            }
        })) {
        return;
    }
    DebugLaunch launch;
    if (node) {
        launch.adapter = DebugLaunch::Adapter::Node;
    } else {
        launch.python = projectInterpreter();
        if (launch.python.isEmpty()) {
            offerPythonSetup(tr("Debug"));
            return;
        }
    }
    launch.program = editor->filePath();
    launch.workingDirectory = projectRoot_.isEmpty() ? QFileInfo(editor->filePath()).absolutePath() : projectRoot_;
    if (node) {
        const auto relative = QDir(launch.workingDirectory).relativeFilePath(launch.program);
        if (relative.startsWith("../") || QDir::isAbsolutePath(relative)) {
            launch.workingDirectory = QFileInfo(launch.program).absolutePath();
        }
    }
    startDebugging(launch);
}

void MainWindow::startDebugging(const DebugLaunch& launch) {
    if (debugSession_->isActive()) {
        QMessageBox::information(this, tr("Debug"), tr("A debug session is already running. Stop it first (Ctrl+F2)."));
        return;
    }
    lastDebugLaunch_ = launch.isJavaScript() ? DebugLaunch{} : launch;
    debugPanel_->clearConsole();
    showBottomPanel(debugPanel_);
    const QString target = launch.adapter == DebugLaunch::Adapter::Chrome ? QStringLiteral("Chrome")
        : launch.module.isEmpty() ? QFileInfo(launch.program).fileName() : launch.module;
    statusBar()->showMessage(tr("Debugging %1").arg(target), kDebugMessageMs);
    debugSession_->start(launch);
}

void MainWindow::onDebugFinished(bool failedToStart) {
    if (!failedToStart) {
        statusBar()->showMessage(tr("Debug session ended"), kDebugMessageMs);
        return;
    }
    if (debugSession_->isJavaScript()) {
        statusBar()->showMessage(tr("JavaScript debugging failed. See the Debug console."), kDebugMessageMs);
        debugPanel_->focusConsole({});
        return;
    }
    const QString errors = debugSession_->errorOutput();
    appendLog(errors);
    if (!errors.contains(QStringLiteral("No module named debugpy"))) {
        QMessageBox::warning(this, tr("Debug"), tr("The debugger could not start. See the Log panel for details."));
        return;
    }
    const QString python = lastDebugLaunch_.python;
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, tr("Debug"),
        tr("Debugging needs the debugpy package, which is not installed for\n%1\n\nInstall it now?").arg(QDir::toNativeSeparators(python)));
    if (answer == QMessageBox::Yes) {
        installDebugpy(lastDebugLaunch_);
    }
}

void MainWindow::installDebugpy(const DebugLaunch& launch) {
    // uv 建的虛擬環境沒有 pip：這時改用 uv 安裝 / A venv made by uv has no pip: then uv installs it.
    const QString uv = QStandardPaths::findExecutable(QStringLiteral("uv"));
    QStringList command = {launch.python, "-m", "pip", "install", "debugpy"};
    if (!hasPip(launch.python) && !uv.isEmpty()) {
        command = {uv, "pip", "install", "--python", launch.python, "debugpy"};
    }
    auto* process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::readyReadStandardOutput, this,
            [this, process] { appendLog(QString::fromUtf8(process->readAllStandardOutput())); });
    connect(process, &QProcess::finished, this, [this, process, launch](int exitCode, QProcess::ExitStatus status) {
        process->deleteLater();
        if (status != QProcess::NormalExit || exitCode != 0) {
            QMessageBox::warning(this, tr("Debug"), tr("Installing debugpy failed. See the Log panel for details."));
            return;
        }
        statusBar()->showMessage(tr("debugpy installed"), kDebugMessageMs);
        startDebugging(launch);
    });
    // 程式啟動不了時不會有 finished：在這裡回報並釋放行程 / A program that never starts emits no finished: report and
    // release the process here.
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            process->deleteLater();
            appendLog(process->errorString());
            QMessageBox::warning(this, tr("Debug"), tr("Installing debugpy failed. See the Log panel for details."));
        }
    });
    appendLog(tr("Installing debugpy: %1").arg(command.join(u' ')));
    statusBar()->showMessage(tr("Installing debugpy…"), kDebugMessageMs);
    process->start(command.first(), command.mid(1));
}

void MainWindow::showExecutionLine(const QString& path, int line) {
    executionPath_ = path;
    executionLine_ = line;
    openLocation(path, {line, 0});
    for (CodeEditor* editor : editors()) {
        editor->setExecutionLine(pathKey(editor->filePath()) == pathKey(path) ? line : -1);
    }
}

void MainWindow::loadBreakpoints() {
    if (projectRoot_.isEmpty()) {
        return;
    }
    const std::unique_ptr<QSettings> settings = openSettings();
    breakpoints_->load(settings->value(projectKey(projectRoot_, settings_keys::kBreakpoints)).toStringList());
}

void MainWindow::saveBreakpoints() {
    if (projectRoot_.isEmpty()) {
        return;
    }
    const std::unique_ptr<QSettings> settings = openSettings();
    const QStringList entries = breakpoints_->save();
    const QString key = projectKey(projectRoot_, settings_keys::kBreakpoints);
    if (entries.isEmpty()) {
        settings->remove(key);
    } else {
        settings->setValue(key, entries);
    }
}

}  // namespace je
