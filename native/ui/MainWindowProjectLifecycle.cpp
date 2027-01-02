// MainWindow 的專案生命週期：歡迎畫面、新專案、關閉專案、覆蓋率執行與除錯的補充動作。
// The project lifecycle of MainWindow: the welcome screen, new and closed projects, runs with
// coverage and the remaining debugger actions.

#include "ui/MainWindow.h"

#include "ui/AgentHandoffDialog.h"

#include "core/BackgroundTasks.h"
#include "core/ConsoleProcess.h"
#include "core/FileIndex.h"
#include "core/LspTypes.h"
#include "core/Packages.h"
#include "core/ProjectLifecycle.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/CoveragePanel.h"
#include "ui/DebugSession.h"
#include "ui/DevContainerSession.h"
#include "ui/EditorSplit.h"
#include "ui/FindBar.h"
#include "ui/GitExtras.h"
#include "ui/GitIntegration.h"
#include "ui/Icons.h"
#include "ui/LspManager.h"
#include "ui/MainMenuBar.h"
#include "ui/NewProjectDialog.h"
#include "ui/NotificationCenter.h"
#include "ui/PythonDiscovery.h"
#include "ui/RemoteInstall.h"
#include "core/BreakpointStore.h"
#include "ui/EditingTools.h"
#include "ui/NavigationActions.h"
#include "ui/RunPanel.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"
#include "ui/TestsPanel.h"
#include "ui/Theme.h"
#include "ui/WelcomePage.h"
#include "ui/ToolDock.h"
#include "ui/ToolWindows.h"

#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLayout>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolBar>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kCoverageBarWidth = 3;

QColor coverageColour(CoverageMark mark) {
    const Theme& theme = currentTheme();
    switch (mark) {
    case CoverageMark::Covered:
        return theme.vcsAdded;
    case CoverageMark::Missing:
        return theme.errorUnderline;
    case CoverageMark::Partial:
        return theme.warningUnderline;
    case CoverageMark::None:
        break;
    }
    return {};
}

// 透過分頁的關閉要求逐一關掉終端機，面板的空白頁與焦點才會照它自己的規則更新
// Close each terminal through its tab's close request, so the panel updates its empty page and focus by its
// own rules.
void closeTerminals(TerminalPanel* panel) {
    for (TerminalWidget* terminal : panel->findChildren<TerminalWidget*>()) {
        QWidget* parent = terminal->parentWidget();
        while (parent != nullptr && qobject_cast<QTabWidget*>(parent) == nullptr) {
            parent = parent->parentWidget();
        }
        auto* tabs = qobject_cast<QTabWidget*>(parent);
        // 終端機可能包在整頁裡（Python Console 與變數窗格），找含有它的那個分頁
        // The terminal may sit inside a whole page (the Python Console with its variables pane): find the tab holding it.
        int index = -1;
        for (int at = 0; tabs != nullptr && at < tabs->count() && index < 0; ++at) {
            QWidget* page = tabs->widget(at);
            index = page == terminal || page->isAncestorOf(terminal) ? at : -1;
        }
        if (index >= 0) {
            emit tabs->tabCloseRequested(index);
        }
    }
}

}  // namespace

void MainWindow::createProjectLifecycle() {
    welcome_ = new WelcomePage(centralWidget());
    // 伸展比例 1：歡迎畫面出現時要佔滿整個中央區 / Stretch 1: the welcome screen fills the whole centre when shown.
    static_cast<QVBoxLayout*>(centralWidget()->layout())->addWidget(welcome_, 1);
    welcome_->hide();
    connect(welcome_, &WelcomePage::openProjectRequested, this, [this](const QString& root, bool newWindow) {
        if (!newWindow) {
            openProject(root);
            return;
        }
        auto* window = new MainWindow;
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->resize(size());
        window->openProject(root);
        window->show();
    });
    connect(welcome_, &WelcomePage::newProjectRequested, this, &MainWindow::newProject);
    connect(welcome_, &WelcomePage::openFolderRequested, this, [this] { openFolderDialog(); });
    connect(welcome_, &WelcomePage::cloneRequested, this, [this] { git_->extras()->cloneRepository(); });
    connect(welcome_, &WelcomePage::settingsRequested, this, [this](const QString& page) { showSettings(page); });
    connect(welcome_, &WelcomePage::downloadPythonRequested, this, &MainWindow::downloadPython);
    // 搜尋結果出來才決定要不要顯示下載提示 / The download notice waits for the search results.
    connect(&PythonDiscovery::instance(), &PythonDiscovery::updated, welcome_, [this] {
        welcome_->setPythonMissing(PythonDiscovery::instance().interpreters().isEmpty());
    });
    coveragePanel_ = new CoveragePanel(this);
    toolWindows_->addPanel(QStringLiteral("coverage"), coveragePanel_, tr("Coverage"));
    connect(coveragePanel_, &CoveragePanel::fileActivated, this, [this](const QString& path) { openFile(path); });
    connect(coveragePanel_, &CoveragePanel::selectionChanged, this, [this] {
        coverageMarks_ = coveragePanel_->marks();
        coverageKeyPath_.clear();
        coverageKey_.clear();
        showCoverage_ = !coverageMarks_.isEmpty();
        for (auto* editor : tabs_->findChildren<CodeEditor*>()) {
            editor->gutter()->update();
        }
    });
    connect(coveragePanel_, &CoveragePanel::reportReady, this, [this] { showToolPanel(coveragePanel_); });
    connect(coveragePanel_, &CoveragePanel::reportFailed, this, [this](const QString& detail) {
        appendLog(detail);
        statusBar()->showMessage(detail, kStatusMessageMs);
    });
    connect(fileIndex_, &FileIndex::projectChanged, this, [this] {
        coverageRequests_.clear();
        coveragePanel_->clear();
    });
}

void MainWindow::addProjectLifecycleActions(QMenu* file) {
    addAction(file, tr("New Project…"), QKeySequence(), [this] { newProject(); });
    addAction(file, tr("Close Project"), QKeySequence(), [this] { closeProject(); });
}

void MainWindow::addCoverageActions(QMenu* runMenu) {
    addAction(runMenu, tr("Run with Coverage"), QKeySequence(), [this] { runSelectedWithCoverage(); });
    addAction(runMenu, tr("Show Code Coverage Data"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F6), [this] {
        showCoverage_ = !showCoverage_ && !coverageMarks_.isEmpty();
        if (showCoverage_) {
            showToolPanel(coveragePanel_);
        }
        for (auto* editor : tabs_->findChildren<CodeEditor*>()) {
            editor->gutter()->update();
        }
    });
    // debugpy 的 stepIn／next 沒有逐次忽略 justMyCode 的選項：Force 版本做一般的逐步執行
    // debugpy's stepIn and next have no per-request justMyCode override: the Force variants step normally.
    QAction* forceInto = addAction(runMenu, tr("Force Step Into"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_F7),
                                   [this] { debugByHand()->stepInto(); });
    QAction* forceOver = addAction(runMenu, tr("Force Step Over"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_F8),
                                   [this] { debugByHand()->stepOver(); });
    const auto update = [this, forceInto, forceOver] {
        forceInto->setEnabled(debugSession_->isPaused());
        forceOver->setEnabled(debugSession_->isPaused());
    };
    connect(debugSession_, &DebugSession::stateChanged, this, update);
    update();
}

void MainWindow::addCoverageToolbarAction(QToolBar* toolbar, QAction* before) {
    auto* action = new QAction(icon(IconId::Coverage, IconTone::Success), tr("Run with Coverage"), toolbar);
    connect(action, &QAction::triggered, this, [this] { runSelectedWithCoverage(); });
    toolbar->insertAction(before, action);
}

void MainWindow::showWelcome() {
    if (welcome_ == nullptr || welcome_->isVisible()) {
        return;
    }
    // 歡迎畫面時收起所有工具視窗；版面記下來，開專案時還原
    // The welcome screen hides every tool window; the layout is kept and restored on opening a project.
    welcomeState_ = saveState();
    PythonDiscovery::instance().ensureScanned();
    welcome_->setPythonMissing(PythonDiscovery::instance().hasScanned() && PythonDiscovery::instance().interpreters().isEmpty());
    for (QDockWidget* dock : findChildren<QDockWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
        dock->hide();
    }
    for (QToolBar* toolbar : findChildren<QToolBar*>(QString(), Qt::FindDirectChildrenOnly)) {
        toolbar->hide();
    }
    static_cast<MainMenuBar*>(menuBar())->setHeaderless(true);
    tabs_->hide();
    findBar_->hide();
    // 分割編輯器把分頁放在自己的容器裡；容器不收起來會佔掉上半部
    // Split editors keep the tabs in a container of their own, which would take the top half if left shown.
    if (split_ != nullptr) {
        split_->splitter()->hide();
    }
    welcome_->refresh();
    welcome_->show();
    setWindowTitle(tr("Welcome to JEditor Native"));
}

void MainWindow::hideWelcome(const QString& project) {
    if (welcome_ == nullptr || !welcome_->isVisible()) {
        return;
    }
    welcome_->hide();
    if (split_ != nullptr) {
        split_->splitter()->show();
    }
    tabs_->show();
    if (!welcomeState_.isEmpty()) {
        restoreTemporaryLayout(welcomeState_, project);
    }
    for (QToolBar* toolbar : findChildren<QToolBar*>(QString(), Qt::FindDirectChildrenOnly)) {
        toolbar->show();
    }
    static_cast<MainMenuBar*>(menuBar())->setHeaderless(false);
    welcomeState_.clear();
}

QByteArray MainWindow::layoutToSave() const {
    return welcome_ != nullptr && welcome_->isVisible() && !welcomeState_.isEmpty() ? welcomeState_ : saveState();
}

bool MainWindow::shouldOpenLastProject(const QString& root) const {
    return shouldOpenAsProject(root, QCoreApplication::applicationDirPath());
}

bool MainWindow::confirmStopProjectProcesses() {
    if (run_->runningTitles().isEmpty() && !tests_->isRunning() && !debugSession_->isActive()) {
        return true;
    }
    // 像 PyCharm 關專案時問要不要結束還在跑的程式 / As PyCharm asks whether to end running programs on closing a project.
    return QMessageBox::question(this, tr("Close Project"),
                                 tr("Programs started from this project are still running. Stop them and continue?"))
        == QMessageBox::Yes;
}

void MainWindow::leaveProject() {
    flushContextTime();
    activeContext_.clear();
    saveProjectSession();
    for (const QString& title : run_->runningTitles()) {
        run_->stopTitled(title);
    }
    tests_->stop();
    debugSession_->stop();
    saveBreakpoints();
    closeTabs(editors());
    // 像 PyCharm 關掉專案視窗：終端機（含 Python Console）屬於專案，留著會停在舊資料夾與舊的虛擬環境
    // As PyCharm closes the project's frame: terminals (the Python Console included) belong to the project and
    // would otherwise stay in its folder with its virtual environment active.
    closeTerminals(terminal_);
    devContainer_->close();
    // 關分頁會記下離開的位置，所以清瀏覽紀錄要放在後面 / Closing tabs records the place left, so the history is cleared after.
    history_ = NavigationHistory();
    // 關掉的分頁屬於這個專案，下一個專案不能重開它們 / Closed tabs belong to this project; the next one cannot reopen them.
    closedTabs_.clear();
    lastPlace_ = {};
    lineModel_.reset();
    lineModelRoot_.clear();
}

void MainWindow::closeProject() {
    if (projectRoot_.isEmpty()) {
        showWelcome();
        return;
    }
    if (!confirmLeaveProject([this] { closeProject(); })) {
        return;
    }
    leaveProject();
    // 關掉專案就停掉它的語言伺服器與 Git 狀態，不留在背景吃記憶體；書籤與助記符也換成「沒有專案」
    // Closing a project stops its language servers and Git status instead of leaving them in the background;
    // bookmarks and mnemonics switch to "no project" too.
    lsp_->setProjectRoot(QString());
    git_->setProjectRoot(QString());
    editing_->setProjectRoot(QString());
    navigation_->setProjectRoot(QString());
    projectRoot_.clear();
    breakpoints_->clear();
    // 行程的目前目錄離開專案：Windows 不會鎖住資料夾，新終端機也不會開在舊專案裡
    // The process leaves the project folder, so Windows does not keep it locked and new terminals do not
    // open in the old project.
    if (!QDir::setCurrent(QDir::homePath()) && !QDir::setCurrent(QCoreApplication::applicationDirPath())) {
        QDir::setCurrent(QDir::tempPath());
    }
    terminal_->setContext(QDir::currentPath(), QProcessEnvironment::systemEnvironment());
    projectDock_->setWindowTitle(tr("Project"));
    // 關掉的專案的執行設定不能留著：Shift+F10 會在沒有專案時執行它們
    // The closed project's run configurations must go, or Shift+F10 would run them with no project open.
    runConfigs_.clear();
    selectedRun_.clear();
    refreshRunSelector();
    fileIndex_->rebuild({});
    showWelcome();
}

void MainWindow::newProject() {
    NewProjectDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted || dialog.projectPath().isEmpty()) {
        return;
    }
    requestOpenProject(dialog.projectPath());
}

void MainWindow::attachCoverage(CodeEditor* editor) {
    editor->addGutterPainter([this, editor](QPainter& painter, int line, const QRect& cell) {
        if (!showCoverage_ || coverageMarks_.isEmpty()) {
            return;
        }
        // 路徑鍵只在檔案換了路徑時重算 / The path key is only recomputed when the file's path changes.
        if (editor->filePath() != coverageKeyPath_) {
            coverageKeyPath_ = editor->filePath();
            coverageKey_ = pathKey(coverageKeyPath_);
        }
        const auto it = coverageMarks_.constFind(coverageKey_);
        if (it == coverageMarks_.constEnd() || line >= it->size()) {
            return;
        }
        const QColor colour = coverageColour(it->at(line));
        if (colour.isValid()) {
            painter.fillRect(cell.left(), cell.top(), kCoverageBarWidth, cell.height(), colour);
        }
    });
}

void MainWindow::runSelectedWithCoverage() {
    if (const std::optional<RunConfig> config = selectedRunConfig()) {
        runWithCoverage(*config);
    } else {
        statusBar()->showMessage(tr("Open a Python file or choose a run configuration"), kStatusMessageMs);
    }
}

void MainWindow::runWithCoverage(const RunConfig& config) {
    if (config.kind == RunConfig::Kind::Shell) {
        statusBar()->showMessage(tr("Shell scripts support Run only. Choose a Python configuration for debugging or coverage."),
                                 kStatusMessageMs);
        return;
    }
    if (!saveAll([this, config] { runWithCoverage(config); })) {
        return;
    }
    const quint64 request = ++nextCoverageRequest_;
    coverageRequests_.insert(config.name, request);
    prepareCommand(config, [this, config, request](const RunCommand& command) {
        if (coverageRequests_.value(config.name) == request) {
            checkCoverage(config, command, request);
        }
    });
}

void MainWindow::checkCoverage(const RunConfig& config, const RunCommand& command, quint64 request) {
    const auto start = [this, config, command, request] {
        if (coverageRequests_.value(config.name) == request) {
            coverageRequests_.remove(config.name);
            startCoverageRun(config, command);
        }
    };
    auto check = command;
    check.arguments = {QStringLiteral("-c"), QStringLiteral("import coverage")};
    auto* probe = new ConsoleProcess(check, this);
    const auto task = BackgroundTasks::instance().start(probe, tr("Check coverage package"), [probe] { probe->stop(); });
    connect(probe, &ConsoleProcess::finished, this,
            [this, probe, command, start, config, request, task](int exitCode, bool crashed, const QString& error) {
        BackgroundTasks::instance().finish(task);
        probe->deleteLater();
        if (coverageRequests_.value(config.name) != request) {
            return;
        }
        if (crashed || !error.isEmpty()) {
            coverageRequests_.remove(config.name);
            if (!error.isEmpty()) {
                statusBar()->showMessage(error, kStatusMessageMs);
            }
        } else if (exitCode == 0) {
            start();
        } else {
            const QString python = command.remote ? command.remote->python + QStringLiteral("  ") + command.remote->destination()
                                                  : QDir::toNativeSeparators(command.program);
            const auto answer = QMessageBox::question(
                this, tr("Run with Coverage"),
                tr("Coverage needs the coverage package, which is not installed for\n%1\n\nInstall it now?").arg(python));
            if (answer != QMessageBox::Yes || coverageRequests_.value(config.name) != request) {
                return;
            }
            if (command.remote) {
                installRemotePackage(this, tr("Run with Coverage"), *command.remote, QStringLiteral("coverage"), start);
            } else {
                installPythonPackage(command.program, QStringLiteral("coverage"), start);
            }
        }
    });
}

void MainWindow::startCoverageRun(const RunConfig& config, const RunCommand& command) {
    showToolPanel(run_);
    std::function<void()> rerun;
    if (command.remote) {
        rerun = [this, config] { runWithCoverage(config); };
    }
    coveragePanel_->run(run_, config, command, projectRoot_, std::move(rerun));
}

void MainWindow::installPythonPackage(const QString& python, const QString& package, const std::function<void()>& done) {
    // uv 建的虛擬環境沒有 pip：這時改用 uv 安裝；找 pip 與 uv 要讀磁碟與 PATH，放到工作執行緒
    // A venv made by uv has no pip: then uv installs it. Looking for pip and uv reads the disk and PATH, so it
    // runs on a worker thread.
    auto* watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, package, done] {
        watcher->deleteLater();
        startPackageInstall(watcher->result(), package, done);
    });
    watcher->setFuture(QtConcurrent::run([python, package] {
        return preferredPackageCommand(python, {QStringLiteral("install"), package}, interpreterHasPip(python),
                                       QStandardPaths::findExecutable(QStringLiteral("uv")));
    }));
}

void MainWindow::startPackageInstall(const QStringList& command, const QString& package, const std::function<void()>& done) {
    auto* process = new ConsoleProcess({command.first(), command.mid(1), {}, QProcessEnvironment::systemEnvironment()}, this);
    const auto task = BackgroundTasks::instance().start(process, tr("Install %1").arg(package), [process] { process->stop(); });
    connect(process, &ConsoleProcess::received, this, [this](const QList<ConsoleSpan>& spans, bool) {
        QString text;
        for (const auto& span : spans) {
            text.append(span.text);
        }
        appendLog(text);
    });
    connect(process, &ConsoleProcess::finished, this,
            [this, process, package, done, task](int exitCode, bool crashed, const QString& error) {
        BackgroundTasks::instance().finish(task);
        process->deleteLater();
        if (!error.isEmpty()) {
            appendLog(error);
        }
        const bool failed = crashed || exitCode != 0;
        NotificationCenter::post(this, {.group = QStringLiteral("Python Packages"),
                                        .type = failed ? NotificationType::Error : NotificationType::Information,
                                        .title = failed ? tr("Installing %1 failed. See the Log panel for details.").arg(package)
                                                        : tr("%1 installed").arg(package),
                                        .actions = failed ? QList<NotificationAction>{{tr("Show Log"), [this] { showToolPanel(log_); }}}
                                                          : QList<NotificationAction>{}});
        if (!failed) {
            done();
        }
    });
    appendLog(tr("Installing %1: %2").arg(package, command.join(u' ')));
}

}  // namespace je
