// MainWindow 的 PyCharm 工具：Git Log、VCS 彈出選單、執行與除錯補充、Python Console、工具視窗版面、
// 介面縮放、本機歷史、草稿檔、說明與匯出文字。
// MainWindow's PyCharm tools: Git Log, the VCS popup, run and debug extras, the Python Console, tool
// window layout, interface zoom, Local History, scratch files, help and text export.

#include "ui/MainWindow.h"

#include "core/BreakpointStore.h"
#include "core/ConsoleInput.h"
#include "core/LocalHistory.h"
#include "core/ProcessList.h"
#include "core/Settings.h"
#include "ui/BreakpointsListDialog.h"
#include "ui/CodeEditor.h"
#include "ui/DatabasePanel.h"
#include "ui/DebugSession.h"
#include "ui/GitExtras.h"
#include "ui/GitIntegration.h"
#include "ui/GitLogPanel.h"
#include "ui/JsonPathPanel.h"
#include "ui/DiagramPanel.h"
#include "ui/LearnPanel.h"
#include "ui/MicroPythonPanel.h"
#include "ui/AssistantPanel.h"
#include "ui/AiCompletion.h"
#include "ui/UsagePanel.h"
#include "ui/LocalHistoryDialog.h"
#include "ui/QuickOpenDialog.h"
#include "ui/RecentChangesDialog.h"
#include "ui/RunPanel.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"
#include "ui/TestsPanel.h"
#include "ui/Theme.h"
#include "ui/ToolExport.h"
#include "ui/UiMetrics.h"
#include "ui/DatabaseSettingsPage.h"
#include "ui/ToolDock.h"
#include "ui/ToolWindows.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QKeyEvent>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QTimeZone>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kStretchStep = 40;
constexpr double kMaximizedShare = 0.9;
constexpr char kManualAttach[] = "<manual>";
constexpr char kPythonDocsSearch[] = "https://docs.python.org/3/search.html?q=%1";

// 在選單列找某個選單（比對翻譯後的標題）/ Find a menu in the menu bar by its translated title.
QMenu* findMenu(QMenuBar* bar, const QString& title) {
    for (QAction* action : bar->actions()) {
        if (action->menu() != nullptr && action->text() == title) {
            return action->menu();
        }
    }
    return nullptr;
}

QDockWidget* dockContaining(QWidget* widget) {
    for (QWidget* parent = widget; parent != nullptr; parent = parent->parentWidget()) {
        if (auto* dock = qobject_cast<QDockWidget*>(parent)) {
            return dock;
        }
    }
    return nullptr;
}

/// 工具視窗有焦點時，Ctrl+Alt+Shift+方向鍵調整它的大小（PyCharm 的 Stretch to …）；其他時候不攔這些鍵。
/// While a tool window has focus, Ctrl+Alt+Shift+arrows resize it (PyCharm's Stretch to …); the keys
/// are left alone everywhere else.
class ToolWindowKeys : public QObject {
public:
    ToolWindowKeys(QMainWindow* window, QObject* parent) : QObject(parent), window_(window) {}

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) {
            return false;
        }
        const auto* key = static_cast<QKeyEvent*>(event);
        const Qt::KeyboardModifiers wanted = Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier;
        const bool arrow = key->key() == Qt::Key_Left || key->key() == Qt::Key_Right || key->key() == Qt::Key_Up
                           || key->key() == Qt::Key_Down;
        auto* dock = qobject_cast<QDockWidget*>(watched);
        if (!arrow || (key->modifiers() & ~Qt::KeypadModifier) != wanted || dock == nullptr) {
            return false;
        }
        if (event->type() == QEvent::ShortcutOverride) {
            event->accept();
            return true;
        }
        stretch(dock, key->key());
        return true;
    }

private:
    void stretch(QDockWidget* dock, int key) {
        const Qt::DockWidgetArea area = window_->dockWidgetArea(dock);
        const bool vertical = area == Qt::TopDockWidgetArea || area == Qt::BottomDockWidgetArea;
        const int size = vertical ? dock->height() : dock->width();
        // 往工具視窗所在的那一側以外的方向按，就是把它拉大 / Pressing away from the window's own side grows it.
        const bool grow = (area == Qt::BottomDockWidgetArea && key == Qt::Key_Up) || (area == Qt::TopDockWidgetArea && key == Qt::Key_Down)
                          || (area == Qt::LeftDockWidgetArea && key == Qt::Key_Right)
                          || (area == Qt::RightDockWidgetArea && key == Qt::Key_Left);
        // 每步的距離跟著介面字型縮放 / Each step follows the UI font size.
        const int step = scaled(kStretchStep);
        const int delta = grow ? step : -step;
        const int extent = std::max(step, size + delta);
        if (dock->isFloating()) {
            dock->resize(vertical ? dock->width() : extent, vertical ? extent : dock->height());
        } else {
            window_->resizeDocks({dock}, {extent}, vertical ? Qt::Vertical : Qt::Horizontal);
        }
    }

    QMainWindow* window_;
};

}  // namespace

void MainWindow::createTools() {
    gitLog_ = new GitLogPanel(git_->repository(), git_->extras(), this);
    toolWindows_->addPanel(QStringLiteral("git"), gitLog_, tr("Git"));
    connect(gitLog_, &GitLogPanel::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
    localHistory_ = std::make_unique<LocalHistory>(QDir(configDirectory()).filePath(QStringLiteral("LocalHistory")));
    // 舊版本在背景清掉，不拖慢啟動 / Old revisions are pruned in the background, without slowing start-up.
    localHistory_->pruneAsync();
    auto* keys = new ToolWindowKeys(this, this);
    for (QDockWidget* dock : findChildren<QDockWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
        dock->installEventFilter(keys);
    }
    connect(toolWindows_, &ToolWindows::dockAdded, keys, [keys](QDockWidget* dock) { dock->installEventFilter(keys); });
    // 記住最後一個有焦點的工具視窗，F12 跳回去 / Remember the last tool window with focus, for F12.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (QDockWidget* dock = dockContaining(now); dock != nullptr && dock->parentWidget() == this) {
            lastToolDock_ = dock;
        }
    });

    // Tools › MicroPython：第一次使用才建立面板；動作建在這裡，Tools 選單再把它加進去
    // Tools › MicroPython: the panel is created on first use; the action is built here and the Tools menu adds it.
    auto* microPython = new QAction(tr("MicroPython"), this);
    microPython->setObjectName(QStringLiteral("microPythonAction"));
    toolWindows_->link(QStringLiteral("microPython"), microPython);
    connect(microPython, &QAction::triggered, this, [this] {
        auto* panel = findChild<MicroPythonPanel*>();
        if (!panel) {
            panel = new MicroPythonPanel([this] { return projectInterpreter(); }, [this] {
                CodeEditor* editor = currentEditor();
                return editor ? MicroPythonPanel::Context{editor->filePath(), editor->toPlainText(), projectRoot_}
                              : MicroPythonPanel::Context{{}, {}, projectRoot_};
            }, {}, this);
            toolWindows_->addPanel(QStringLiteral("microPython"), panel, tr("MicroPython"));
            connect(panel, &MicroPythonPanel::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
            connect(panel, &MicroPythonPanel::pythonMissing, this, [this] { offerPythonSetup(tr("MicroPython")); });
            connect(panel, &MicroPythonPanel::installRequested, this, [this, target = QPointer<MicroPythonPanel>(panel)](const QString& python) {
                installPythonPackage(python, QStringLiteral("mpremote"), [target] {
                    if (target) {
                        target->refreshDevices();
                    }
                });
            });
            // REPL 在終端機分頁裡跑，直接用 mpremote 的互動介面 / The REPL runs in a Terminal tab, on mpremote's own console.
            connect(panel, &MicroPythonPanel::replRequested, this, [this](const QStringList& command, const QString& title) {
                showToolPanel(terminal_);
                terminal_->openCommand(command, projectRoot_.isEmpty() ? QDir::homePath() : projectRoot_,
                                       QProcessEnvironment::systemEnvironment(), title);
            });
        }
        showToolPanel(panel);
    });
}

void MainWindow::addToolActions() {
    createTools();
    QMenu* runMenu = findMenu(menuBar(), tr("R&un"));
    QMenu* gitMenu = findMenu(menuBar(), GitIntegration::tr("&Git"));
    QMenu* view = findMenu(menuBar(), tr("&View"));
    QMenu* help = findMenu(menuBar(), tr("&Help"));
    if (runMenu != nullptr) {
        addRunToolActions(runMenu);
    }
    if (gitMenu != nullptr) {
        gitMenu->addSeparator();
        toolWindows_->link(QStringLiteral("git"), addAction(gitMenu, tr("Git Log"), QKeySequence(Qt::ALT | Qt::Key_9), [this] { showToolPanel(gitLog_); }));
        addAction(gitMenu, tr("VCS Operations Popup…"), QKeySequence(Qt::ALT | Qt::Key_QuoteLeft), [this] { git_->showOperationsPopup(); });
        addAction(gitMenu, tr("Show Local History…"), QKeySequence(), [this] {
            if (CodeEditor* editor = currentEditor()) {
                showLocalHistory(editor->filePath());
            }
        });
    }
    addPullRequestActions(gitMenu, view);
    if (view != nullptr) {
        addLayoutActions(view);
        // PyCharm：View › Recent Changes（Alt+Shift+C）/ PyCharm: View › Recent Changes (Alt+Shift+C).
        addAction(view, tr("Recent Changes"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_C), [this] { showRecentChanges(); });
    }
    QMenu* tools = new QMenu(tr("&Tools"), this);
    menuBar()->insertMenu(help != nullptr ? help->menuAction() : nullptr, tools);
    addAction(tools, tr("New Scratch File…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_Insert), [this] { newScratchFile(); });
    addAction(tools, tr("Scratch Files…"), QKeySequence(), [this] { listScratchFiles(); });
    addAction(tools, tr("Execute Selection in Python Console"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_E), [this] { executeInPythonConsole(); });
    addPerformanceActions(runMenu, tools);
    toolWindows_->link(QStringLiteral("remoteHosts"), addAction(tools, tr("Remote Hosts"), QKeySequence(), [this] { showRemoteHosts(); }));
    auto* jsonPath = addAction(tools, tr("JSONPath"), {}, [this] {
        auto* panel = findChild<JsonPathPanel*>();
        if (!panel) {
            panel = new JsonPathPanel(this);
            toolWindows_->addPanel(QStringLiteral("jsonPath"), panel, tr("JSONPath"));
            panel->followEditors(tabs_, split_, [this] { return currentEditor(); });
        }
        showToolPanel(panel);
        panel->focusQuery();
    });
    jsonPath->setObjectName(QStringLiteral("jsonPathAction"));
    toolWindows_->link(QStringLiteral("jsonPath"), jsonPath);
    // PyCharm 的 Show Diagram；第一次使用才建立面板 / PyCharm's Show Diagram. The panel is created on first use.
    toolWindows_->link(QStringLiteral("diagram"), addAction(tools, tr("Show Diagram"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_U), [this] { showDiagram(); }), tr("Diagram"));
    addContextActions(tools);
    addDeploymentActions(tools);
    addMcpActions(tools);
    addShareActions(tools);
    addRemoteDevelopmentActions(tools);
    addDevContainerActions(tools);
    addPythonPackageActions(view, tools);
    addHttpClientActions(tools);
    addFrameworkActions(tools);
    addAssistantActions(tools);
    addAction(tools, tr("Export to Text File…"), QKeySequence(Qt::ALT | Qt::Key_O), [this] { exportToTextFile(); });
    if (help != nullptr) {
        addAction(help, tr("Context Help"), QKeySequence(Qt::Key_F1), [this] { contextHelp(); });
        toolWindows_->link(QStringLiteral("learn"), addAction(help, tr("Learn IDE Features"), QKeySequence(), [this] { showLearn(); }), tr("Learn"));
        addAction(help, tr("Run Performance Script…"), QKeySequence(), [this] { runPerformanceScript(); });
    }
}

// AI 助理、整行補全與資料庫 / The AI assistant, whole-line completion and the database.
void MainWindow::addAssistantActions(QMenu* tools) {
    toolWindows_->link(QStringLiteral("agents"), addAction(tools, tr("Agents"), QKeySequence(), [this] { showAgentPanel(); }));
    addAction(tools, tr("Agent Workflows…"), QKeySequence(), [this] { showAgentWorkflows(); });
    addAction(tools, tr("Next Agent That Needs You"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_A), [this] { goToNextAgent(); });
    toolWindows_->link(QStringLiteral("assistant"), addAction(tools, tr("AI Assistant"), QKeySequence(), [this] { showAssistant(); }));
    tools->addAction(findChild<QAction*>(QStringLiteral("microPythonAction"), Qt::FindDirectChildrenOnly));
    addAction(tools, tr("Complete Line Locally"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Backslash), [this] { completeLineLocally(); });
    addAction(tools, tr("Complete Line with Local Model"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_Backslash),
              [this] { completeLineWithLocalModel(); });
    addAction(tools, tr("Configure Local Model…"), QKeySequence(), [this] { configureLocalModel(); });
    addAction(tools, tr("Complete Line with AI"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Backslash), [this] {
        auto* completion = findChild<AiCompletion*>();
        if (!completion) {
            completion = new AiCompletion({}, this);
            connect(completion, &AiCompletion::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
        }
        completion->complete(currentEditor());
    });
    QAction* database = addAction(tools, tr("Database"), QKeySequence(), [this] {
        auto* panel = findChild<DatabasePanel*>();
        if (!panel) {
            panel = new DatabasePanel([this] { return projectInterpreter(); }, this);
            toolWindows_->addPanel(QStringLiteral("database"), panel, tr("Database"));
            // 頁面以它自己的標題找，翻譯後才對得上 / The page is found by its own title, which stays right once translated.
            connect(panel, &DatabasePanel::configureRequested, this, [this] { showSettings(DatabaseSettingsPage::tr("Database")); });
        }
        showToolPanel(panel);
    });
    toolWindows_->link(QStringLiteral("database"), database);
}

void MainWindow::showAssistant() {
    auto* panel = findChild<AssistantPanel*>();
    if (!panel) {
        panel = new AssistantPanel([this] {
            CodeEditor* editor = currentEditor();
            if (!editor) {
                return AssistantPanel::Context{{}, {}, {}, projectRoot_};
            }
            const QString selection = editor->textCursor().selectedText().replace(QChar::ParagraphSeparator, u'\n');
            return AssistantPanel::Context{editor->filePath(), editor->toPlainText(), selection, projectRoot_};
        }, {}, this);
        toolWindows_->addPanel(QStringLiteral("assistant"), panel, tr("AI Assistant"));
        panel->setToolRunner([this](const QString& name, const QJsonObject& input, std::function<void(const QString&, bool)> done) {
            runAgentTool(name, input, std::move(done));
        });
        connect(panel, &AssistantPanel::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
    }
    showToolPanel(panel);
}

void MainWindow::showLearn() {
    auto* panel = findChild<LearnPanel*>();
    if (!panel) {
        panel = new LearnPanel(this);
        toolWindows_->addPanel(QStringLiteral("learn"), panel, tr("Learn"));
        connect(panel, &LearnPanel::practiceReady, this, [this](const QString& path) { openFile(path); });
        connect(panel, &LearnPanel::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
    }
    // 所有選單動作，包括外掛指令；Find Action 觸發的也算 / Every menu action, plugin commands included; Find Action counts too.
    panel->watch(findChildren<QAction*>());
    showToolPanel(panel);
}

void MainWindow::showDiagram() {
    CodeEditor* editor = currentEditor();
    const QString path = editor ? editor->filePath() : QString();
    if (path.isEmpty() || (!path.endsWith(QLatin1String(".py"), Qt::CaseInsensitive)
                           && !path.endsWith(QLatin1String(".pyi"), Qt::CaseInsensitive))) {
        statusBar()->showMessage(tr("Open a saved Python file to show its class diagram"), kStatusMessageMs);
        return;
    }
    auto* panel = findChild<DiagramPanel*>();
    if (!panel) {
        panel = new DiagramPanel(this);
        toolWindows_->addPanel(QStringLiteral("diagram"), panel, tr("Diagram"));
        connect(panel, &DiagramPanel::classActivated, this,
                [this](const QString& file, int line, int column) { openLocation(file, {line, column}); });
        connect(panel, &DiagramPanel::message, this, [this](const QString& text) {
            statusBar()->showMessage(text, kStatusMessageMs);
        });
    }
    showToolPanel(panel);
    panel->showFor(path, usageBuffers(editors()));
}

void MainWindow::addRunToolActions(QMenu* runMenu) {
    runMenu->addSeparator();
    addAction(runMenu, tr("Rerun"), QKeySequence(Qt::CTRL | Qt::Key_F5), [this] {
        if (!run_->rerunCurrent()) {
            runSelected();
        }
    });
    addAction(runMenu, tr("Rerun Tests"), QKeySequence(Qt::SHIFT | Qt::ALT | Qt::Key_R), [this] { tests_->rerun(); });
    addAction(runMenu, tr("Debug…"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_F9), [this] { debugPopup(); });
    addAction(runMenu, tr("Stop Background Processes…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F2), [this] { stopBackgroundProcesses(); });
    runMenu->addSeparator();
    addAction(runMenu, tr("Show Execution Point"), QKeySequence(Qt::ALT | Qt::Key_F10), [this] {
        if (!executionPath_.isEmpty()) {
            openLocation(executionPath_, {executionLine_, 0});
        }
    });
    addAction(runMenu, tr("Smart Step Into"), QKeySequence(Qt::SHIFT | Qt::Key_F7), [this] { smartStepInto(); });
    addAction(runMenu, tr("Force Run to Cursor"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F9), [this] {
        if (CodeEditor* editor = currentEditor()) {
            debugByHand()->forceRunToLine(editor->filePath(), editor->textCursor().blockNumber());
        }
    });
    addAction(runMenu, tr("Toggle Temporary Line Breakpoint"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_F8),
              [this] { toggleTemporaryBreakpoint(); });
    addAction(runMenu, tr("View Breakpoints…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F8), [this] { viewBreakpoints(); });
    addAction(runMenu, tr("Attach to Process…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F5), [this] { attachToProcess(); });
}

void MainWindow::addLayoutActions(QMenu* view) {
    view->addSeparator();
    addAction(view, tr("Open as Editor Tab"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Return),
              [this] { toggleToolTab(); });
    addAction(view, tr("Quick Actions…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Return),
              [this] { showQuickToolActions(); });
    addAction(view, tr("Jump to Last Tool Window"), QKeySequence(Qt::Key_F12), [this] { jumpToLastToolWindow(); });
    addAction(view, tr("Maximize Tool Window"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Apostrophe), [this] { toggleMaximizeToolWindow(); });
    addAction(view, tr("Restore Default Layout"), QKeySequence(Qt::SHIFT | Qt::Key_F12), [this] { restoreDefaultLayout(); });
    QMenu* zoom = view->addMenu(tr("Zoom IDE"));
    addAction(zoom, tr("Zoom In IDE"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Equal), [] { ThemeManager::instance().zoomUi(1); });
    addAction(zoom, tr("Zoom Out IDE"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Minus), [] { ThemeManager::instance().zoomUi(-1); });
    addAction(zoom, tr("Reset IDE Zoom"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_0), [] { ThemeManager::instance().resetUiZoom(); });
}

QDockWidget* MainWindow::lastToolWindow() const {
    if (lastToolDock_ && lastToolDock_->widget()) {
        return lastToolDock_;
    }
    if (auto* dock = toolWindows_->homeOf(toolWindows_->currentPanel())) {
        return dock;
    }
    return projectDock_;
}

void MainWindow::jumpToLastToolWindow() {
    QDockWidget* dock = lastToolWindow();
    dock->show();
    dock->raise();
    const auto* pages = qobject_cast<QTabWidget*>(dock->widget());
    if (QWidget* target = pages != nullptr ? pages->currentWidget() : dock->widget()) {
        target->setFocus();
    }
}

void MainWindow::toggleMaximizeToolWindow(QDockWidget* dock) {
    if (!layoutBeforeMaximize_.isEmpty()) {
        restoreTemporaryLayout(std::exchange(layoutBeforeMaximize_, {}));
        return;
    }
    if (!dock) {
        dock = dockContaining(QApplication::focusWidget());
    }
    if (!dock || dock->parentWidget() != this) {
        dock = lastToolWindow();
    }
    if (dock->isFloating()) {
        dock->isMaximized() ? dock->showNormal() : dock->showMaximized();
        return;
    }
    layoutBeforeMaximize_ = saveState();
    const bool vertical = dockWidgetArea(dock) == Qt::BottomDockWidgetArea || dockWidgetArea(dock) == Qt::TopDockWidgetArea;
    dock->show();
    dock->raise();
    resizeDocks({dock}, {static_cast<int>((vertical ? height() : width()) * kMaximizedShare)}, vertical ? Qt::Vertical : Qt::Horizontal);
}

void MainWindow::executeInPythonConsole() {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr) {
        return;
    }
    const QTextCursor cursor = editor->textCursor();
    QString code = cursor.hasSelection() ? cursor.selectedText() : cursor.block().text();
    code.replace(QChar::ParagraphSeparator, u'\n');
    if (pythonConsole_ == nullptr || !pythonConsole_->isRunning()) {
        openPythonConsole();
    }
    if (pythonConsole_ == nullptr) {
        return;
    }
    showToolPanel(terminal_);
    terminal_->showTerminal(pythonConsole_);
    pythonConsole_->sendText(prepareConsoleInput(code));
    editor->setFocus();
}

void MainWindow::toggleTemporaryBreakpoint() {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr || editor->filePath().isEmpty()) {
        return;
    }
    const QString path = editor->filePath();
    const int line = editor->textCursor().blockNumber();
    if (breakpoints_->contains(path, line)) {
        breakpoints_->toggle(path, line);
        return;
    }
    breakpoints_->toggle(path, line);
    BreakpointOptions options;
    options.temporary = true;
    breakpoints_->setOptions(path, line, options);
}

void MainWindow::smartStepInto() {
    CodeEditor* editor = currentEditor();
    debugByHand()->requestStepInTargets(this, [this, editor = QPointer<CodeEditor>(editor)](const QList<DebugSession::StepTarget>& targets) {
        if (targets.size() <= 1) {
            targets.isEmpty() ? debugSession_->stepInto() : debugSession_->stepIntoTarget(targets.first().id);
            return;
        }
        // 一行有好幾個呼叫：讓使用者選要進哪一個 / Several calls on the line: let the user pick one.
        QMenu menu(this);
        for (const DebugSession::StepTarget& target : targets) {
            menu.addAction(target.label, this, [this, id = target.id] { debugSession_->stepIntoTarget(id); });
        }
        const QPoint where = editor != nullptr ? editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()) : QCursor::pos();
        menu.exec(where);
    });
}

void MainWindow::viewBreakpoints() {
    BreakpointsListDialog dialog(breakpoints_, this);
    connect(&dialog, &BreakpointsListDialog::locationActivated, this, [this](const QString& path, int line) { openLocation(path, {line, 0}); });
    dialog.exec();
}

void MainWindow::attachToProcess() {
    // 在背景列出 python 程序與命令列，再找出以 debugpy --listen 啟動的
    // List python processes and their command lines in the background, then pick the debugpy --listen ones.
    auto* watcher = new QFutureWatcher<QList<ProcessInfo>>(this);
    connect(watcher, &QFutureWatcher<QList<ProcessInfo>>::finished, this, [this, watcher] {
        watcher->deleteLater();
        QList<QuickItem> items;
        for (const ProcessInfo& process : watcher->result()) {
            if (const std::optional<ListenAddress> address = debugpyListenAddress(process.commandLine)) {
                const QString target = QStringLiteral("%1:%2").arg(address->host).arg(address->port);
                items.append({QStringLiteral("%1  (pid %2)").arg(target).arg(process.pid), process.commandLine, target});
            }
        }
        items.append({tr("Enter host and port…"), tr("A program started with python -m debugpy --listen"), QLatin1StringView(kManualAttach)});
        auto* dialog = new QuickOpenDialog(this, tr("Attach to a debugpy process"));
        dialog->setKeepOrder(true);
        dialog->setItems(std::move(items));
        connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) { attachToAddress(value.toString()); });
        dialog->popup();
    });
    watcher->setFuture(QtConcurrent::run([] { return listProcesses(QStringLiteral("python")); }));
}

void MainWindow::attachToAddress(const QString& address) {
    if (address == QLatin1StringView(kManualAttach)) {
        attachDebugger();
        return;
    }
    DebugLaunch launch;
    launch.python = projectInterpreter();
    launch.attachHost = address.section(u':', 0, -2);
    launch.attachPort = address.section(u':', -1).toInt();
    launch.workingDirectory = projectRoot_;
    startDebugging(launch);
}

void MainWindow::stopBackgroundProcesses() {
    QMenu menu(this);
    for (const QString& title : run_->runningTitles()) {
        menu.addAction(tr("Run: %1").arg(title), this, [this, title] { run_->stopTitled(title); });
    }
    for (const QString& title : tests_->runningTitles()) {
        menu.addAction(tr("Tests: %1").arg(title), this, [this, title] { tests_->stopTitled(title); });
    }
    if (debugSession_->isActive()) {
        menu.addAction(tr("Debug session"), this, [this] { debugSession_->stop(); });
    }
    if (menu.isEmpty()) {
        statusBar()->showMessage(tr("No background processes are running"), kStatusMessageMs);
        return;
    }
    menu.addSeparator();
    menu.addAction(tr("Stop All"), this, [this] {
        for (const QString& title : run_->runningTitles()) {
            run_->stopTitled(title);
        }
        tests_->stop();
        debugSession_->stop();
    });
    menu.exec(mapToGlobal(rect().center()) - QPoint(menu.sizeHint().width() / 2, 0));
}

void MainWindow::debugPopup() {
    auto* dialog = new QuickOpenDialog(this, tr("Debug configuration"));
    QList<QuickItem> items = {{tr("Current File"), QString(), QString()}};
    for (const RunConfig& config : std::as_const(runConfigs_)) {
        items.append({config.name, runKindName(config.kind) + QStringLiteral("  ") + config.target, config.name});
    }
    dialog->setKeepOrder(true);
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) {
        selectedRun_ = value.toString();
        saveRunConfigs();
        refreshRunSelector();
        debugSelected();
    });
    dialog->popup();
}

void MainWindow::showLocalHistory(const QString& path) {
    showLocalHistoryAt(path, 0);
}

void MainWindow::showRecentChanges() {
    if (localHistory_ == nullptr || projectRoot_.isEmpty()) {
        statusBar()->showMessage(tr("Open a project to see its recent changes."), kStatusMessageMs);
        return;
    }
    RecentChangesDialog::Hooks hooks;
    hooks.showHistory = [this](const QString& path, const QDateTime& revision) {
        showLocalHistoryAt(path, revision.toMSecsSinceEpoch());
    };
    // 和 Local History 的還原一樣經由編輯器，可以復原，存檔後才寫入磁碟。
    // As Local History's revert does, go through the editor so it can be undone and reaches disk on save.
    hooks.restore = [this](const QString& path, const QString& text) {
        const QPointer<CodeEditor> editor = openFile(path);
        if (!editor) {
            return;
        }
        const auto restore = [this, editor, text] {
            if (!editor || editor->isReadOnly() || editor->isSaving()) {
                statusBar()->showMessage(tr("Local history needs a complete editable document."), kStatusMessageMs);
                return;
            }
            editor->replaceDocumentText(text);
        };
        if (editor->isLoading()) {
            connect(editor.data(), &CodeEditor::fileLoaded, this, restore, Qt::SingleShotConnection);
        } else {
            restore();
        }
    };
    auto* dialog = new RecentChangesDialog(localHistory_.get(), projectRoot_, std::move(hooks), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void MainWindow::showLocalHistoryAt(const QString& path, qint64 revisionMs) {
    if (path.isEmpty() || localHistory_ == nullptr) {
        return;
    }
    if (CodeEditor* editor = editorForPath(path); editor && editor->isReadOnly()) {
        statusBar()->showMessage(tr("Local history needs a complete editable document."), kStatusMessageMs);
        return;
    }
    const auto current = [this, path]() -> std::optional<QString> {
        if (CodeEditor* editor = editorForPath(path)) {
            return editor->currentText();
        }
        return std::nullopt;
    };
    const auto revert = [this, path](const HistoryTexts& texts) {
        if (CodeEditor* editor = openFile(path)) {
            const auto restore = [this, editor, texts] {
                if (editor->isReadOnly() || editor->isSaving() || editor->currentText() != texts.current) {
                    statusBar()->showMessage(tr("The document changed. Open Local History again to restore it."), kStatusMessageMs);
                    return;
                }
                editor->replaceDocumentText(texts.selected);
            };
            if (editor->isLoading()) {
                connect(editor, &CodeEditor::fileLoaded, editor, restore, Qt::SingleShotConnection);
            } else {
                restore();
            }
        }
    };
    auto* dialog = new LocalHistoryDialog(localHistory_.get(), path, current, revert, this);
    if (revisionMs > 0) {
        dialog->selectRevision(QDateTime::fromMSecsSinceEpoch(revisionMs, QTimeZone::UTC));
    }
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

void MainWindow::contextHelp() {
    // Python 的說明在 docs.python.org；用系統瀏覽器開，不需要網路模組
    // Python's documentation lives on docs.python.org, opened in the system browser; no network module.
    CodeEditor* editor = currentEditor();
    if (editor == nullptr || editor->languageId() != QStringLiteral("python")) {
        return;
    }
    const QString word = editor->wordAt(editor->textCursor());
    if (!word.isEmpty()) {
        QDesktopServices::openUrl(QUrl(QString::fromLatin1(kPythonDocsSearch).arg(QString::fromLatin1(QUrl::toPercentEncoding(word)))));
    }
}

void MainWindow::exportToTextFile() {
    QPointer<QWidget> source = QApplication::focusWidget();
    const auto* plain = qobject_cast<QPlainTextEdit*>(source);
    const auto* view = qobject_cast<QAbstractItemView*>(source);
    auto* tool = activeToolTab();
    const bool output = plain && (dockContaining(source) || (tool && (source == tool || tool->isAncestorOf(source))));
    if (!output && !(view && view->model())) {
        statusBar()->showMessage(tr("Focus a tool window list or output to export it"), kStatusMessageMs);
        return;
    }
    auto* dialog = new QFileDialog(this, tr("Export to Text File"), projectRoot_, tr("Text files (*.txt)"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setAcceptMode(QFileDialog::AcceptSave);
    dialog->setDefaultSuffix(QStringLiteral("txt"));
    connect(dialog, &QFileDialog::fileSelected, this, [this, source](const QString& path) {
        if (!source || path.isEmpty()) {
            return;
        }
        exportToolText(source, path, this, [this, path](const QString& error) {
            const auto message = error.isEmpty() ? tr("Exported %1").arg(path) : tr("Could not write %1: %2").arg(path, error);
            statusBar()->showMessage(message, kStatusMessageMs);
        });
    });
    dialog->open();
}

}  // namespace je
