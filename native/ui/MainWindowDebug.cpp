#include "core/BackgroundTasks.h"
#include "core/BreakpointStore.h"
#include "core/FileIndex.h"
#include "core/Interpreter.h"
#include "core/JavaScriptDebug.h"
#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/CodeEditor.h"
#include "ui/DebugPanel.h"
#include "ui/Icons.h"
#include "ui/InlineDebugValuesController.h"
#include "ui/MainWindow.h"
#include "ui/RemoteInstall.h"
#include "ui/SharedDebug.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QStatusBar>
#include <QToolButton>

namespace je {

namespace {

constexpr int kDebugMessageMs = 5000;
constexpr int kRemoteDialogWidth = 480;

// 本機的 debugpy.adapter 與遠端的轉接程式都會印出這句（後者沒有引號）/ Both the local debugpy.adapter and the remote
// helper print this (the latter without quotes).
bool debugpyMissing(const QString& errors) {
    static const QRegularExpression missing(QStringLiteral("No module named '?debugpy"));
    return missing.match(errors).hasMatch();
}

// 這個檔案在哪些遠端主機設定裡有對應的遠端路徑 / The remote host profiles that map this file.
QList<RemoteHost> debugHostsFor(const QString& project, const QString& file) {
    QList<RemoteHost> hosts;
    for (const RemoteHost& host : project.isEmpty() ? QList<RemoteHost>() : remoteHosts(project)) {
        if (!host.relativeFile(file).isEmpty()) {
            hosts.append(host);
        }
    }
    return hosts;
}

DebugLaunch remoteLaunch(const RemoteHost& host, const QString& file, const QStringList& arguments) {
    DebugLaunch launch;
    launch.remote = host;
    launch.program = file;
    launch.arguments = arguments;
    launch.workingDirectory = host.project;
    return launch;
}

// 選主機與參數並確認要在遠端執行（非模態）/ Choose the host and arguments and confirm the remote run (non-modal).
void askRemoteDebug(QWidget* parent, const QList<RemoteHost>& hosts, const QString& file,
                    const std::function<void(const DebugLaunch&)>& start) {
    auto* dialog = new QDialog(parent);
    dialog->setObjectName("remoteDebugConfirm");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(MainWindow::tr("Debug on Remote Host"));
    dialog->setMinimumWidth(scaled(kRemoteDialogWidth));
    auto* form = new QFormLayout(dialog);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto* profile = new QComboBox(dialog);
    profile->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    for (const RemoteHost& host : hosts) {
        profile->addItem(host.name + QStringLiteral("   ") + host.destination());
    }
    auto* remoteFile = new QLineEdit(dialog);
    remoteFile->setReadOnly(true);
    auto* arguments = new QLineEdit(dialog);
    arguments->setObjectName("remoteDebugArguments");
    auto* note = new QLabel(MainWindow::tr("Runs the remote copy under debugpy over this connection; upload changed files first "
                                           "(Tools › Deployment). Stopping ends the remote program. Omit secrets from the arguments."),
                            dialog);
    note->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(MainWindow::tr("Debug"));
    form->addRow(MainWindow::tr("Remote interpreter:"), profile);
    form->addRow(MainWindow::tr("Remote file:"), remoteFile);
    form->addRow(MainWindow::tr("Script arguments:"), arguments);
    form->addRow(note);
    form->addRow(buttons);
    const auto update = [hosts, file, profile, remoteFile] {
        const RemoteHost host = hosts.value(profile->currentIndex());
        remoteFile->setText(host.root + u'/' + host.relativeFile(file));
        remoteFile->setCursorPosition(0);
    };
    QObject::connect(profile, &QComboBox::currentIndexChanged, dialog, update);
    update();
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [dialog, hosts, file, profile, arguments, start] {
        const DebugLaunch launch = remoteLaunch(hosts.value(profile->currentIndex()), file, QProcess::splitCommand(arguments->text()));
        dialog->accept();
        start(launch);
    });
    dialog->open();
}

// 遠端沒有 debugpy：問過使用者後在遠端用 pip 安裝，成功就重新開始除錯；系統管理的 Python 則說明 apt 的做法。
// No debugpy on the host: after asking, install it there with pip and debug again on success; for a system-managed
// Python, explain the apt route instead.
void offerRemoteDebugpy(QWidget* parent, const RemoteHost& host, const std::function<void()>& retry) {
    const auto answer = QMessageBox::question(
        parent, MainWindow::tr("Debug"),
        MainWindow::tr("Remote debugging needs the debugpy package for %1 on %2, which is not installed.\n\n"
                       "Install it there now with pip?")
            .arg(host.python, host.label()));
    if (answer != QMessageBox::Yes) {
        return;
    }
    installRemotePackage(parent, MainWindow::tr("Debug"), host, QStringLiteral("debugpy"), retry);
}

}  // namespace

void MainWindow::createDebugPanel() {
    breakpoints_ = new BreakpointStore(this);
    debugSession_ = new DebugSession(breakpoints_, this);
    debugPanel_ = new DebugPanel(debugSession_, this, fileIndex_);
    // 先建立：結束時它要比 onDebugFinished 早知道是誰開始的 / Created first: when a session ends it must know before onDebugFinished runs.
    sharedDebug_ = new SharedDebug(debugSession_, this);
    connect(fileIndex_, &FileIndex::projectChanged, sharedDebug_, [this] {
        sharedDebug_->clearComparison();
        if (handoff_) {
            handoff_->expireDebugStop(true);
        }
    });
    connect(sharedDebug_, &SharedDebug::stopChosen, this, [this](const QString& text) {
        handoffDialog()->addDebugStop(text, sharedDebug_->stopCurrent());
    });
    connect(sharedDebug_, &SharedDebug::stopExpired, this, [this](bool ended) {
        if (handoff_) {
            handoff_->expireDebugStop(ended);
        }
    });
    debugPanel_->addBar(sharedDebug_->createBar(debugPanel_));
    connect(sharedDebug_, &SharedDebug::failureActivated, this,
            [this](const QString& path, int line) { openLocation(path, {line, 0}); });
    // 偵錯視窗沒有打開時也看得到、也能接手 / Visible, and able to take over, while the Debug window is closed.
    takeOverButton_ = new QToolButton(this);
    takeOverButton_->setObjectName(QStringLiteral("TakeOverDebugger"));
    takeOverButton_->setText(tr("AI is debugging: Take Over"));
    takeOverButton_->setToolTip(tr("Take control of the debug session. The AI client waits until you hand it back."));
    connect(takeOverButton_, &QToolButton::clicked, sharedDebug_, &SharedDebug::takeOver);
    connect(sharedDebug_, &SharedDebug::controlChanged, this, &MainWindow::updateDebugControl);
    connect(debugPanel_, &DebugPanel::message, this, [this](const QString& text) {
        statusBar()->showMessage(text, kDebugMessageMs);
    });
    connect(debugSession_, &DebugSession::locationReached, this, &MainWindow::showExecutionLine);
    connect(debugSession_, &DebugSession::finished, this, &MainWindow::onDebugFinished);
    connect(debugSession_, &DebugSession::stateChanged, this, &MainWindow::updateDebugState);
    // 暫停時在行尾顯示區域變數的值 / Show the locals' values after the line ends while paused.
    new InlineDebugValuesController(debugSession_, debugPanel_, [this] { return editors(); }, this);
}

void MainWindow::createDebugActions(QMenu* runMenu) {
    runMenu->addSeparator();
    addJavaScriptDebugActions(runMenu);
    addAction(runMenu, tr("Toggle Line Breakpoint"), QKeySequence(Qt::CTRL | Qt::Key_F8), onEditor(&CodeEditor::toggleBreakpoint));
    // 逐步執行的動作只在暫停時啟用，所以 F7、F8 平常不會被攔下來
    // Stepping actions are enabled only while paused, so F7 and F8 are not taken otherwise.
    const auto onSession = [this](void (DebugSession::*method)()) { return [this, method] { (debugByHand()->*method)(); }; };
    QAction* resume = addAction(runMenu, tr("Resume Program"), QKeySequence(Qt::Key_F9), onSession(&DebugSession::resume));
    pauseAction_ = addAction(runMenu, tr("Pause Program"), QKeySequence(), onSession(&DebugSession::pause));
    QAction* stepOver = addAction(runMenu, tr("Step Over"), QKeySequence(Qt::Key_F8), onSession(&DebugSession::stepOver));
    QAction* stepInto = addAction(runMenu, tr("Step Into"), QKeySequence(Qt::Key_F7), onSession(&DebugSession::stepInto));
    QAction* stepOut = addAction(runMenu, tr("Step Out"), QKeySequence(Qt::SHIFT | Qt::Key_F8), onSession(&DebugSession::stepOut));
    QAction* runToCursor = addAction(runMenu, tr("Run to Cursor"), QKeySequence(Qt::ALT | Qt::Key_F9), [this] {
        if (CodeEditor* editor = currentEditor()) {
            debugByHand()->runToLine(editor->filePath(), editor->textCursor().blockNumber());
        }
    });
    QAction* jump = addAction(runMenu, tr("Jump to Cursor"), QKeySequence(), [this] {
        if (CodeEditor* editor = currentEditor()) {
            debugByHand()->jumpToLine(editor->filePath(), editor->textCursor().blockNumber(), this, [this](bool ok, const QString& reason) {
                if (!ok) {
                    statusBar()->showMessage(tr("Cannot jump to this line: %1").arg(reason), kDebugMessageMs);
                }
            });
        }
    });
    // 在遠端主機（例如 Raspberry Pi）上除錯目前的檔案 / Debug the current file on a remote host such as a Raspberry Pi.
    QAction* remoteDebug = runMenu->addAction(tr("Debug on Remote Host…"));
    connect(remoteDebug, &QAction::triggered, this, [this, remoteDebug] {
        CodeEditor* editor = currentEditor();
        const auto hosts = editor && editor->languageId() == "python" ? debugHostsFor(projectRoot_, editor->filePath()) : QList<RemoteHost>();
        if (hosts.isEmpty()) {
            statusBar()->showMessage(tr("Open a Python file of a project with a remote interpreter (Settings › Remote Interpreters)"), kDebugMessageMs);
            return;
        }
        if (saveAll([this, remoteDebug, target = QPointer<CodeEditor>(editor)] {
                if (target && currentEditor() == target) {
                    remoteDebug->trigger();
                }
            })) {
            askRemoteDebug(this, hosts, editor->filePath(), [this](const DebugLaunch& launch) { startDebugging(launch); });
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
    pausedActions_ = {resume, stepOver, stepInto, stepOut, runToCursor, jump, evaluate};
    resume->setIcon(icon(IconId::Resume, IconTone::Success));
    pauseAction_->setIcon(icon(IconId::Pause));
    stepOver->setIcon(icon(IconId::StepOver));
    stepInto->setIcon(icon(IconId::StepInto));
    stepOut->setIcon(icon(IconId::StepOut));
    runToCursor->setIcon(icon(IconId::Locate));
    stopDebugAction_->setIcon(icon(IconId::Stop, IconTone::Error));
    for (QAction* action : {resume, pauseAction_, stepOver, stepInto, stepOut, runToCursor, stopDebugAction_}) {
        if (!action->shortcut().isEmpty()) {
            action->setToolTip(QStringLiteral("%1 (%2)").arg(action->text(), action->shortcut().toString(QKeySequence::NativeText)));
        }
        debugPanel_->addToolbarAction(action);
    }
    auto* send = new QAction(icon(IconId::Terminal), tr("Send to Agent"), this);
    send->setObjectName(QStringLiteral("sendDebugState"));
    send->setToolTip(tr("Put the call stack and the variables in an agent's terminal"));
    connect(send, &QAction::triggered, this, &MainWindow::sendDebugStateToAgent);
    debugPanel_->addToolbarAction(send);
    pausedActions_.append(send);
    auto* choose = runMenu->addAction(icon(IconId::Pin), tr("Choose Stop Details for Handoff…"));
    choose->setObjectName(QStringLiteral("chooseDebugStop"));
    connect(choose, &QAction::triggered, this, [this] { sharedDebug_->chooseStop(debugPanel_, projectRoot_); });
    debugPanel_->addToolbarAction(choose);
    pausedActions_.append(choose);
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
    // 遠端開發的專案在遠端主機上除錯 / A remote development project is debugged on its remote host.
    if (const std::optional<RemoteHost> host = node ? std::optional<RemoteHost>() : remoteProjectHost();
        host && !host->relativeFile(editor->filePath()).isEmpty()) {
        debugConfig(configForFile(editor->filePath()));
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

DebugSession* MainWindow::debugByHand() {
    sharedDebug_->takeOver();
    return debugSession_;
}

void MainWindow::updateDebugControl() {
    const bool client = sharedDebug_->clientControls();
    takeOverButton_->setVisible(client);
    // 剛接手：把停下來的地方帶到眼前 / Just taken over: bring the place where it stopped into view.
    if (std::exchange(clientDebugs_, client) && !client && debugSession_->isActive()) {
        showBottomPanel(debugPanel_);
        if (!executionPath_.isEmpty()) {
            showExecutionLine(QString(executionPath_), executionLine_);
        }
    }
}

void MainWindow::startDebugging(DebugLaunch launch, bool byClient) {
    if (debugSession_->isActive()) {
        QMessageBox::information(this, tr("Debug"), tr("A debug session is already running. Stop it first (Ctrl+F2)."));
        return;
    }
    const std::unique_ptr<QSettings> settings = openSettings();
    launch.justMyCode = launch.exceptionFilters.has_value() || settings->value(settings_keys::kDebugJustMyCode, true).toBool();
    launch.childProcesses = settings->value(settings_keys::kDebugChildProcesses, true).toBool();
    lastDebugLaunch_ = launch.isJavaScript() ? DebugLaunch{} : launch;
    debugPanel_->clearConsole();
    if (!byClient) {
        showBottomPanel(debugPanel_);
    }
    const QString target = launch.adapter == DebugLaunch::Adapter::Chrome ? QStringLiteral("Chrome")
        : launch.module.isEmpty() ? QFileInfo(launch.program).fileName() : launch.module;
    statusBar()->showMessage(launch.remote ? tr("Debugging %1 on %2").arg(target, launch.remote->label()) : tr("Debugging %1").arg(target),
                             kDebugMessageMs);
    debugSession_->start(launch);
}

void MainWindow::onDebugFinished(bool failedToStart) {
    const auto launch = std::exchange(lastDebugLaunch_, {});
    if (!failedToStart) {
        statusBar()->showMessage(tr("Debug session ended"), kDebugMessageMs);
        return;
    }
    if (sharedDebug_->startedByClient()) {
        // 原因交給用戶端，不打斷使用者 / The client gets the reason; the user is not interrupted.
        appendLog(debugSession_->errorOutput());
        statusBar()->showMessage(tr("The debugger could not start. See the Log panel for details."), kDebugMessageMs);
        return;
    }
    if (debugSession_->isJavaScript()) {
        statusBar()->showMessage(tr("JavaScript debugging failed. See the Debug console."), kDebugMessageMs);
        debugPanel_->focusConsole({});
        return;
    }
    const QString errors = debugSession_->errorOutput();
    appendLog(errors);
    if (!debugpyMissing(errors)) {
        QMessageBox::warning(this, tr("Debug"), tr("The debugger could not start. See the Log panel for details."));
        return;
    }
    if (launch.remote) {
        offerRemoteDebugpy(this, *launch.remote, [this, launch] { startDebugging(launch); });
        return;
    }
    const QString python = launch.python;
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, tr("Debug"),
        tr("Debugging needs the debugpy package, which is not installed for\n%1\n\nInstall it now?").arg(QDir::toNativeSeparators(python)));
    if (answer == QMessageBox::Yes) {
        // 和 coverage 共用安裝流程：pip 與 uv 的判斷在工作執行緒做 / Shares the coverage install flow, which decides
        // between pip and uv on a worker thread.
        if (!launch.orderedCases.isEmpty()) {
            installPythonPackage(python, QStringLiteral("debugpy"), [this] {
                statusBar()->showMessage(tr("Review the sequence again before starting the debugger."), kDebugMessageMs);
            });
        } else {
            installPythonPackage(python, QStringLiteral("debugpy"), [this, launch] { startDebugging(launch); });
        }
    }
}

void MainWindow::showExecutionLine(const QString& path, int line) {
    executionPath_ = path;
    executionLine_ = line;
    // AI 用戶端逐步執行時只標出那一行，不換分頁也不搶焦點 / While an AI client steps, only mark the line: no tab changes and no focus is taken.
    if (!sharedDebug_->clientControls()) {
        openLocation(path, {line, 0});
    }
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
