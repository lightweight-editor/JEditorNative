#include "ui/MainWindow.h"
#include "ui/UiMetrics.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/FuzzyMatch.h"
#include "core/GitRepository.h"
#include "core/LaunchRequest.h"
#include "core/LocalHistory.h"
#include "core/Interpreter.h"
#include "core/ProcessStats.h"
#include "core/ProjectRoot.h"
#include "core/ReviewComments.h"
#include "core/Settings.h"
#include "ui/AgentLimitsView.h"
#include "ui/CodeEditor.h"
#include "ui/CompareDialog.h"
#include "ui/NavigationActions.h"
#include "ui/DebugPanel.h"
#include "ui/DevContainerSession.h"
#include "ui/EditingTools.h"
#include "ui/EditorLsp.h"
#include "ui/EditorDecorations.h"
#include "ui/EditorSplit.h"
#include "ui/EmptyEditor.h"
#include "ui/FindBar.h"
#include "ui/GitIntegration.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/AgentWorkflows.h"
#include "ui/Icons.h"
#include "ui/UsagePanel.h"
#include "ui/ReplaceJob.h"
#include "ui/LspManager.h"
#include "ui/McpBridge.h"
#include "ui/ImageViewer.h"
#include "ui/MainMenuBar.h"
#include "ui/MarkdownPane.h"
#include "ui/MediaPlayerClient.h"
#include "ui/NotebookWindow.h"
#include "ui/ProblemsPanel.h"
#include "ui/AppearanceMenu.h"
#include "ui/ElidingLabel.h"
#include "ui/PluginCommands.h"
#include "ui/ProjectView.h"
#include "ui/PythonConsolePage.h"
#include "ui/RecoveryController.h"
#include "ui/RefactorIntegration.h"
#include "ui/StructurePanel.h"
#include "ui/QuickOpenDialog.h"
#include "ui/RunPanel.h"
#include "ui/SearchPanel.h"
#include "ui/SettingsDialog.h"
#include "ui/SettingsTransferDialog.h"
#include "ui/ShareSession.h"
#include "ui/SnippetController.h"
#include "ui/TestsPanel.h"
#include "ui/TaskIndicator.h"
#include "ui/TrayIcon.h"
#include "ui/TerminalPanel.h"
#include "ui/TerminalWidget.h"
#include "ui/Theme.h"
#include "ui/ToolDock.h"
#include "ui/ToolWindows.h"
#include "ui/UpdateChecker.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLayout>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QSaveFile>
#include <QScreen>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
#include <QTextBlock>
#include <QTabBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>

namespace je {

namespace {

constexpr int kRecentLimit = 30;
constexpr int kInitialSampleMs = 800;
constexpr int kMemoryRefreshMs = 5000;
constexpr int kStatusMessageMs = 5000;
constexpr int kLogLineLimit = 5000;
constexpr qint64 kMaxOpenFileSize = 50LL * 1024 * 1024;
constexpr int kProjectTreeWidth = 260;
constexpr int kBottomPanelHeight = 220;
constexpr double kFirstRunScreenShare = 0.8;
constexpr double kFirstRunProjectShare = 0.18;
constexpr double kFirstRunBottomShare = 0.28;
// 以 16 像素行高設計的尺寸，經 scaled() 跟著字型縮放 / Sizes designed at a 16-pixel line height, scaled with the font.
constexpr int kStatusBarHeight = 28;
constexpr int kStatusLabelMargin = 5;

// 最大化前的視窗可能比儲存的面板還窄。等到可見的視窗收到尺寸，最遲在第一次繪製前才分配空間。
// The normal window can be narrower than a saved dock. Fit the layout on the first visible resize,
// or before the first paint if the window system already gave us the final size.
class InitialDockLayout final : public QObject {
public:
    explicit InitialDockLayout(QMainWindow* window) : QObject(window) {
        window->layout()->setEnabled(false);
        window->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        auto* window = qobject_cast<QMainWindow*>(watched);
        if (window && (event->type() == QEvent::Paint || (event->type() == QEvent::Resize && window->isVisible()))) {
            window->removeEventFilter(this);
            auto* layout = window->layout();
            layout->setEnabled(true);
            layout->invalidate();
            layout->activate();
            deleteLater();
        }
        return false;
    }
};

QPlainTextEdit* createLogView(QWidget* parent) {
    auto* log = new QPlainTextEdit(parent);
    log->setReadOnly(true);
    log->setMaximumBlockCount(kLogLineLimit);
    return log;
}

}  // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), lsp_(new LspManager(this)), fileIndex_(new FileIndex(this)) {
    setObjectName("MainWindow");
    setDockNestingEnabled(true);
    shareInterpreterWithServers();
    // 第一次用到 menuBar() 之前就要換成自己的 / This must be in place before anything calls menuBar().
    setMenuBar(new MainMenuBar(this));
    auto* central = new IslandFrame(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(island::margins());
    layout->setSpacing(0);
    tabs_ = new QTabWidget(central);
    tabs_->setObjectName("EditorTabs");
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);
    tabs_->setDocumentMode(true);
    findBar_ = new FindBar(tabs_);
    layout->addWidget(tabs_, 1);
    setCentralWidget(central);
    central->setPages(tabs_->findChild<QStackedWidget*>());
    connect(tabs_, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);
    connect(tabs_, &QTabWidget::currentChanged, this, &MainWindow::onCurrentTabChanged);
    // 中鍵關分頁與分頁右鍵選單，像 PyCharm / Middle-click closes a tab and the tab bar has a menu, as in PyCharm.
    tabs_->tabBar()->installEventFilter(this);
    tabs_->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tabs_->tabBar(), &QWidget::customContextMenuRequested, this, &MainWindow::showTabMenu);
    fileWatcher_ = new QFileSystemWatcher(this);
    connect(fileWatcher_, &QFileSystemWatcher::fileChanged, this, &MainWindow::onFileChangedOnDisk);
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && isActiveWindow()) {
            checkFilesChangedOnDisk();
        }
    });

    createNotifications();
    createRecovery();
    createDocks();
    createExternalChanges();
    createExclusionAdvice();
    createEditorViewFeatures();
    createEditingTools();
    createNavigationActions();
    createProjectLifecycle();
    createPlots();
    registerToolDocks();
    createMenus();
    createStatusBar();
    toolWindows_->captureDefaults();
    defaultLayout_ = saveState();
    connect(lsp_, &LspManager::log, this, &MainWindow::appendLog);
    watchClipboard();
    // 系統匣圖示與系統通知（TrayIcon.cpp）/ The system tray icon and system notifications (TrayIcon.cpp).
    TrayIcon::attach(this, {run_, tests_, debugSession_, debugPanel_,
                            [this] { return QFileInfo(projectRoot_).fileName(); },
                            [this](QWidget* panel) { showToolPanel(panel); },
                            [this](const QString& root) { requestOpenProject(root); },
                            agents_, [this] { showAgents(); }});
}

MainWindow::~MainWindow() {
    forgetOwnAgents();
    // 子物件在這之後才被刪除；先切斷它們到主視窗的連線，免得最後送出的訊號碰到拆了一半的視窗
    // The children are deleted after this body. Cut their connections to the window first, so a last signal never
    // reaches a half-destroyed window.
    for (QObject* child : findChildren<QObject*>()) {
        QObject::disconnect(child, nullptr, this, nullptr);
    }
}

void MainWindow::createDocks() {
    toolWindows_ = new ToolWindows(this);
    projectTree_ = new ProjectView(this);
    projectDock_ = new ToolDock(tr("Project"), this);
    projectDock_->setObjectName("ProjectDock");
    projectDock_->setWidget(projectTree_->createPanel());
    addDockWidget(Qt::LeftDockWidgetArea, projectDock_);
    connect(projectTree_, &ProjectView::fileActivated, this, [this](const QString& path) { openFile(path); });
    connect(projectTree_, &ProjectView::fileCreated, this, [this](const QString& path, const QByteArray& content) { recordOwnChanges(path, {SavedText{{}, content}}); });
    connect(projectTree_, &ProjectView::runRequested, this, &MainWindow::runFile);
    connect(projectTree_, &ProjectView::testsRequested, this, &MainWindow::runTests);
    connect(projectTree_, &ProjectView::copyPathRequested, this, &MainWindow::copyPathPopup);
    connect(projectTree_, &ProjectView::localHistoryRequested, this, &MainWindow::showLocalHistory);
    connect(projectTree_, &ProjectView::layoutEdited, this, &MainWindow::setProjectLayout);
    connect(fileIndex_, &FileIndex::projectChanged, this, [this] {
        const auto& project = fileIndex_->layout();
        projectTree_->setProject(project);
        lsp_->setProject(project);
        useRemoteLanguageServer();
    });
    connect(projectTree_, &ProjectView::terminalRequested, this, [this](const QString& directory) {
        showToolPanel(terminal_);
        terminal_->openShell(directory, activatedEnvironment(QProcessEnvironment::systemEnvironment(), projectRoot_,
                                                             [](const QString& path) { return QFileInfo(path).isFile(); }));
    });
    connect(projectTree_, &ProjectView::pathRenamed, this, &MainWindow::onPathRenamed);
    connect(projectTree_, &ProjectView::pathDeleted, this, &MainWindow::onPathDeleted);
    connect(projectTree_, &ProjectView::reindexRequested, fileIndex_, &FileIndex::refresh);
    const auto showMessage = [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); };
    connect(projectTree_, &ProjectView::message, this, showMessage);

    problems_ = new ProblemsPanel(lsp_, this);
    connect(problems_, &ProblemsPanel::sendRequested, this, &MainWindow::sendToAgent);
    run_ = new RunPanel(this);
    devContainer_ = new DevContainerSession(run_, this);
    search_ = new SearchPanel(fileIndex_, this);
    connect(search_, &SearchPanel::written, this, &MainWindow::recordOwnChanges);
    usages_ = new UsagePanel(fileIndex_, [this] { return editors(); }, this);
    connect(usages_, &UsagePanel::resultsReady, this, [this] { showToolPanel(usages_); });
    connect(usages_, &UsagePanel::message, this, showMessage);
    createDebugPanel();
    createTestsPanel();
    log_ = createLogView(this);
    toolWindows_->addPanel(QStringLiteral("problems"), problems_, tr("Problems"));
    toolWindows_->addPanel(QStringLiteral("run"), run_, tr("Run"));
    toolWindows_->addPanel(QStringLiteral("find"), search_, tr("Find"));
    toolWindows_->addPanel(QStringLiteral("usages"), usages_, tr("Usages"));
    toolWindows_->addPanel(QStringLiteral("debug"), debugPanel_, tr("Debug"));
    toolWindows_->addPanel(QStringLiteral("tests"), tests_, tr("Tests"));
    terminal_ = new TerminalPanel(this);
    terminal_->setDefaultShell(QProcess::splitCommand(openSettings()->value(settings_keys::kTerminalShell).toString()));
    toolWindows_->addPanel(QStringLiteral("terminal"), terminal_, tr("Terminal"));
    toolWindows_->addPanel(QStringLiteral("log"), log_, tr("Log"));
    resizeDocks({projectDock_}, {scaled(kProjectTreeWidth)}, Qt::Horizontal);
    resizeDocks({toolWindows_->homeOf(run_)}, {scaled(kBottomPanelHeight)}, Qt::Vertical);

    const auto open = [this](const QString& path, int line, int column) { openLocation(path, {line, column}); };
    connect(problems_, &ProblemsPanel::locationActivated, this, open);
    connect(run_, &RunPanel::locationActivated, this, open);
    connect(search_, &SearchPanel::locationActivated, this, open);
    connect(usages_, &LocationsPanel::locationActivated, this, open);
    connect(debugPanel_, &DebugPanel::locationActivated, this, open);

    createGitDock();
    connect(git_, &GitIntegration::log, this, &MainWindow::appendLog);
    connect(git_, &GitIntegration::sendRequested, this, &MainWindow::sendToAgent);
    connect(git_, &GitIntegration::message, this, showMessage);
    connect(terminal_, &TerminalPanel::locationActivated, this, open);
    createCodeIntelligence();
}

void MainWindow::createGitDock() {
    using Access = IntegrationDraftHooks::Access;
    IntegrationDraftHooks draft;
    draft.editor = [this](const QString& project, const QString& path, Access access) -> CodeEditor* {
        if (pathKey(projectRoot_) != pathKey(project)) {
            return nullptr;
        }
        auto* editor = access == Access::Open ? openFile(path) : editorForPath(path);
        auto* current = currentEditor();
        if (current && current->isSecondaryView()) {
            current = current->primaryEditor();
        }
        if (!editor || (access != Access::Find && current != editor)
            || (access != Access::Find && share_ && share_->editor() && share_->editor()->document() == editor->document())) {
            return nullptr;
        }
        return editor;
    };
    draft.owner = [this](const ChangeRef& ref) { return handoff_ ? handoff_->integrationOwner(ref) : QString(); };
    draft.project = [this] { return projectRoot_; };
    draft.impact = [this](const ChangeRef& ref) { return handoff_ ? handoff_->integrationImpact(ref) : tr("Unassigned"); };
    git_ = new GitIntegration(this,
                              {[this] { return currentEditor(); }, [this] { return editors(); },
                               [this](const QString& path) { openFile(path); },
                               [this](std::function<void()> resume) { return saveAll(std::move(resume)); },
                               [this](const QString& path) { requestOpenProject(path); },
                               [this](const QString& path) { reviewProject(path); }, [this] { return agents_; },
                               [this](const QString& folder, const AgentRequest& request) { projectWindow(folder)->startAgent(request); }, [this] { startOnIssue(); },
                               [this](const Coordination& value) { handoffDialog()->addCoordination(value); },
                               [this](const IntegrationReport& report) { handoffDialog()->setIntegration(report); }, draft});
}

QAction* MainWindow::addAction(QMenu* menu, const QString& text, const QKeySequence& shortcut,
                               const std::function<void()>& slot) {
    QAction* action = menu->addAction(text);
    action->setShortcut(shortcut);
    connect(action, &QAction::triggered, this, slot);
    return action;
}

std::function<void()> MainWindow::onEditor(void (CodeEditor::*method)()) {
    return [this, method] {
        if (CodeEditor* editor = currentEditor(); editor && !editor->isReadOnly()) {
            (editor->*method)();
        }
    };
}

std::function<void()> MainWindow::onLsp(void (EditorLsp::*method)()) {
    return [this, method] {
        if (EditorLsp* lsp = currentLsp()) {
            (lsp->*method)();
        }
    };
}

void MainWindow::createMenus() {
    // 快捷鍵照 PyCharm 在 Windows 上的預設 / Shortcuts follow PyCharm's Windows defaults.
    createFileMenu();
    createEditMenu();
    createNavigateMenu();
    createCodeMenus();
    createRunMenu();
    git_->createMenu(menuBar());
    addReviewActions(git_->menu());
    createViewMenu();
    createHelpMenu();
    addToolActions();
    addPyCharmExtras();
    createPluginCommands();
    organizeMenus();
    applyKeymap();
}

void MainWindow::createFileMenu() {
    QMenu* file = menuBar()->addMenu(tr("&File"));
    addAction(file, tr("New File…"), QKeySequence(), [this] { newFile(); });
    addAction(file, tr("New Jupyter Notebook…"), QKeySequence(), [this] {
        NotebookWindow::createNotebook(this, projectRoot_, projectInterpreter());
    });
    // PyCharm 的 Ctrl+O 是覆寫方法、Ctrl+Alt+O 是整理 import，所以開檔不綁快捷鍵（可在鍵盤配置加回）
    // In PyCharm Ctrl+O overrides methods and Ctrl+Alt+O optimizes imports, so opening has no
    // shortcut (the Keymap page can add one back).
    addAction(file, tr("Open File…"), QKeySequence(), [this] { openFileDialog(); });
    addAction(file, tr("Open Folder…"), QKeySequence(), [this] { openFolderDialog(); });
    QMenu* recent = file->addMenu(tr("Open Recent"));
    connect(recent, &QMenu::aboutToShow, this, [this, recent] { populateRecentProjects(recent); });
    addAction(file, tr("Recent Projects…"), QKeySequence(), [this] { recentProjectsPopup(); });
    addProjectLifecycleActions(file);
    file->addSeparator();
    addAction(file, tr("Save"), QKeySequence::Save, [this] { saveWithActions(currentEditor()); });
    addAction(file, tr("Save All"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), [this] { saveAllWithActions(); });
    addAction(file, tr("Close Tab"), QKeySequence(Qt::CTRL | Qt::Key_F4), [this] {
        if (!split_->closeActiveView()) {
            closeTab(tabs_->currentIndex());
        }
    });
    settingsAction_ = addAction(file, tr("Settings…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_S), [this] { showSettings(); });
    QMenu* manage = file->addMenu(tr("Manage IDE Settings"));
    addAction(manage, tr("Export Settings…"), QKeySequence(), [this] { SettingsTransferDialog::exportSettings(this); });
    const auto reapply = [this] {
        ThemeManager::instance().restoreFromSettings();
        SnippetLibrary::instance().reload();
        applyKeymap();
    };
    addAction(manage, tr("Import Settings…"), QKeySequence(), [this, reapply] { SettingsTransferDialog::importSettings(this, reapply); });
    manage->addSeparator();
    addAction(manage, tr("Settings Repository…"), QKeySequence(), [this] { SettingsTransferDialog::chooseRepository(this); });
    addAction(manage, tr("Push Settings to Repository"), QKeySequence(), [this] { SettingsTransferDialog::pushRepository(this); });
    addAction(manage, tr("Pull Settings from Repository"), QKeySequence(), [this, reapply] {
        SettingsTransferDialog::pullRepository(this, reapply);
    });
    addSettingsSync(manage, reapply);
    addAction(file, tr("Force Refresh"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F5), [this] {
        if (!projectRoot_.isEmpty()) {
            fileIndex_->refresh();
            git_->repository()->scheduleRefresh();
        }
    });
    addAction(file, tr("Reload All from Disk"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Y), [this] { reloadAllFromDisk(); });
    const ComparisonHooks comparison{[this](const QString& path) { return openFile(path); }, [this] { return editors(); }};
    addAction(file, tr("Compare Files…"), {}, [this, comparison] {
        const auto* editor = currentEditor();
        chooseComparison(this, ComparisonKind::Files, editor ? editor->filePath() : projectRoot_, comparison);
    });
    addAction(file, tr("Compare Folders…"), {}, [this, comparison] {
        chooseComparison(this, ComparisonKind::Folders, projectRoot_, comparison);
    });
    editing_->addFileMenuActions(file);
    file->addSeparator();
    addAction(file, tr("Exit"), QKeySequence(), [this] { close(); });
}

void MainWindow::createEditMenu() {
    QMenu* edit = menuBar()->addMenu(tr("&Edit"));
    addAction(edit, tr("Undo"), QKeySequence::Undo, onEditor(&QPlainTextEdit::undo));
    // 照使用者 PyCharm 的鍵盤配置（Windows Proper Redo）：Ctrl+Y 與 Ctrl+Shift+Z 都是重做
    // As in the user's PyCharm keymap ("Windows Proper Redo"): Ctrl+Y and Ctrl+Shift+Z both redo.
    addAction(edit, tr("Redo"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), onEditor(&QPlainTextEdit::redo))
        ->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z), QKeySequence(Qt::CTRL | Qt::Key_Y)});
    edit->addSeparator();
    addAction(edit, tr("Copy Path/Reference…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::ALT | Qt::Key_C), [this] {
        if (CodeEditor* editor = currentEditor()) {
            copyPathPopup(editor->filePath());
        }
    });
    addAction(edit, tr("Copy Absolute Path"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_C), [this] {
        if (CodeEditor* editor = currentEditor(); editor != nullptr && !editor->filePath().isEmpty()) {
            copyToClipboard(QDir::toNativeSeparators(editor->filePath()));
        }
    });
    addAction(edit, tr("Paste from History…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V), [this] { pasteFromHistory(); });
    edit->addSeparator();
    addAction(edit, tr("Find…"), QKeySequence::Find, [this] { findBar_->showBar(false); });
    addAction(edit, tr("Replace…"), QKeySequence(Qt::CTRL | Qt::Key_R), [this] { findBar_->showBar(true); });
    addAction(edit, tr("Find Next"), QKeySequence(Qt::Key_F3), [this] { findBar_->findNext(false); });
    addAction(edit, tr("Find Previous"), QKeySequence(Qt::SHIFT | Qt::Key_F3), [this] { findBar_->findNext(true); });
    addAction(edit, tr("Find in Files…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F), [this] {
        showToolPanel(search_);
        search_->focusSearch(currentEditor() != nullptr ? currentEditor()->textCursor().selectedText() : QString());
    });
    addAction(edit, tr("Replace in Files…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R), [this] {
        showToolPanel(search_);
        search_->focusReplace(currentEditor() != nullptr ? currentEditor()->textCursor().selectedText() : QString());
    });
    addStructuralSearchActions(edit);
    edit->addSeparator();
    addAction(edit, tr("Comment with Line Comment"), QKeySequence(Qt::CTRL | Qt::Key_Slash), onEditor(&CodeEditor::toggleComment));
    addAction(edit, tr("Duplicate Line or Selection"), QKeySequence(Qt::CTRL | Qt::Key_D), onEditor(&CodeEditor::duplicateLine));
    // 使用者的鍵盤配置拿掉了刪除整行的快捷鍵；要 PyCharm 預設的 Ctrl+Y 時設 keymap/DeleteLine=Ctrl+Y
    // The user's keymap leaves Delete Line unbound; keymap/DeleteLine=Ctrl+Y restores PyCharm's default.
    addAction(edit, tr("Delete Line"), QKeySequence(), onEditor(&CodeEditor::deleteLines));
    addAction(edit, tr("Start New Line\tShift+Enter"), QKeySequence(), onEditor(&CodeEditor::startNewLine));
    addAction(edit, tr("Start New Line Before Current\tCtrl+Alt+Enter"), QKeySequence(),
              onEditor(&CodeEditor::startNewLineBefore));
    addCaretActions(edit);
    addAction(edit, tr("Move Line Up"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Up), [this] {
        if (CodeEditor* editor = currentEditor()) {
            editor->moveLines(-1);
        }
    });
    addAction(edit, tr("Move Line Down"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Down), [this] {
        if (CodeEditor* editor = currentEditor()) {
            editor->moveLines(1);
        }
    });
    editing_->addEditMenuActions(edit);
    navigation_->addEditMenuActions(edit);
}

void MainWindow::createNavigateMenu() {
    QMenu* navigate = menuBar()->addMenu(tr("&Navigate"));
    auto* file = addAction(navigate, tr("Go to File…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N), [this] { goToFile(); });
    addAction(navigate, tr("Go to Line…"), QKeySequence(Qt::CTRL | Qt::Key_G), [this] { goToLine(); });
    addAction(navigate, tr("File Structure…"), QKeySequence(Qt::CTRL | Qt::Key_F12), [this] { fileStructure(); });
    auto* recent = addAction(navigate, tr("Recent Files…"), QKeySequence(Qt::CTRL | Qt::Key_E), [this] { recentFiles(); });
    auto* command = addAction(navigate, tr("Find Action…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A), [this] { findAction(); });
    createRunToolbar();
    new EmptyEditor(tabs_, {{IconId::File, file}, {IconId::Clock, recent}, {IconId::ChevronRight, command}});
    navigate->addSeparator();
    addAction(navigate, tr("Back"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Left), [this] { navigateBack(); });
    addAction(navigate, tr("Forward"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Right), [this] { navigateForward(); });
    // PyCharm 的 Select In（Alt+F1）：專案視窗、檔案總管、終端機或提交視窗 / PyCharm's Select In.
    addAction(navigate, tr("Select In…"), QKeySequence(Qt::ALT | Qt::Key_F1), [this] { navigation_->selectIn(); });
    navigate->addSeparator();
    addAction(navigate, tr("Go to Declaration"), QKeySequence(Qt::CTRL | Qt::Key_B), [this] {
        if (EditorLsp* lsp = currentLsp()) {
            lsp->goToDefinition(currentEditor()->textCursor().position());
        }
    });
    addAction(navigate, tr("Find Usages"), QKeySequence(Qt::ALT | Qt::Key_F7),
              [this] { usages_->find(currentEditor(), currentLsp(), false); });
    addAction(navigate, tr("Find Usages Settings…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_F7),
              [this] { usages_->find(currentEditor(), currentLsp(), true); });
    navigate->addSeparator();
    addAction(navigate, tr("Next Tab"), QKeySequence(Qt::ALT | Qt::Key_Right),
              [this] { tabs_->setCurrentIndex((tabs_->currentIndex() + 1) % std::max(1, tabs_->count())); });
    addAction(navigate, tr("Previous Tab"), QKeySequence(Qt::ALT | Qt::Key_Left), [this] {
        tabs_->setCurrentIndex((tabs_->currentIndex() + tabs_->count() - 1) % std::max(1, tabs_->count()));
    });
    editing_->addNavigateMenuActions(navigate);
    navigation_->addNavigateMenuActions(navigate);
}

void MainWindow::createCodeMenus() {
    QMenu* code = menuBar()->addMenu(tr("&Code"));
    addAction(code, tr("Basic Completion\tCtrl+Space"), QKeySequence(), [this] {
        if (EditorLsp* lsp = currentLsp()) {
            lsp->requestCompletion(true);
        }
    });
    addAction(code, tr("Quick Documentation"), QKeySequence(Qt::CTRL | Qt::Key_Q), onLsp(&EditorLsp::showDocumentation));
    addAction(code, tr("Reformat Code"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_L), [this] { reformatCode(); });
    addCodeIntelligenceActions(code);
    createRefactoring();
    refactor_->addCodeActions(code);
    navigation_->addCodeMenuActions(code);

    QMenu* refactor = menuBar()->addMenu(tr("&Refactor"));
    addAction(refactor, tr("Rename…"), QKeySequence(Qt::SHIFT | Qt::Key_F6), onLsp(&EditorLsp::rename));
    refactor_->addRefactorActions(refactor);
}

void MainWindow::createRunMenu() {
    QMenu* runMenu = menuBar()->addMenu(tr("R&un"));
    // PyCharm：Shift+F10／Shift+F9 執行或除錯選取的設定，Ctrl+Shift+F10／F9 針對目前檔案
    // PyCharm: Shift+F10 / Shift+F9 run or debug the selected configuration, Ctrl+Shift+F10 / F9 the current file.
    addAction(runMenu, tr("Run Selected Configuration"), QKeySequence(Qt::SHIFT | Qt::Key_F10), [this] { runSelected(); });
    addAction(runMenu, tr("Debug Selected Configuration"), QKeySequence(Qt::SHIFT | Qt::Key_F9), [this] { debugSelected(); });
    addAction(runMenu, tr("Run Current File"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F10), [this] { runCurrentFile(); });
    addAction(runMenu, tr("Debug Current File"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F9), [this] { debugCurrentFile(); });
    addAction(runMenu, tr("Run…"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_F10), [this] { runPopup(); });
    addRunAnythingActions(runMenu);
    addAction(runMenu, tr("Edit Configurations…"), QKeySequence(), [this] { editRunConfigs(); });
    QAction* showServices = addAction(runMenu, tr("Services"), QKeySequence(Qt::ALT | Qt::Key_8), [this] {
        auto* services = findChild<ServicesPanel*>();
        if (!services) {
            services = new ServicesPanel(run_, tests_, this);
            toolWindows_->addPanel(QStringLiteral("services"), services, tr("Services"));
            connect(services, &ServicesPanel::runRequested, this, &MainWindow::runConfig);
            connect(services, &ServicesPanel::editRequested, this, &MainWindow::editRunConfigs);
            connect(services, &ServicesPanel::message, this,
                    [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
            services->setProject(projectRoot_);
            services->setConfigs(runConfigs_);
        }
        showToolPanel(services);
        services->setFocus();
    });
    toolWindows_->link(QStringLiteral("services"), showServices);
    addCoverageActions(runMenu);
    addAction(runMenu, tr("Stop"), QKeySequence(Qt::CTRL | Qt::Key_F2), [this] {
        run_->stop();
        debugSession_->stop();
    });
    createDebugActions(runMenu);
    addDebugExtras(runMenu);
    runMenu->addSeparator();
    addTestActions(runMenu);
    runMenu->addSeparator();
    addAction(runMenu, tr("Restart Language Servers"), QKeySequence(), [this] {
        lsp_->restartAll();
        for (CodeEditor* editor : editors()) {
            lsp_->clientFor(editor->languageId());
            lsp_->linterFor(editor->languageId());
        }
    });
}

void MainWindow::createViewMenu() {
    QMenu* view = menuBar()->addMenu(tr("&View"));
    QAction* projectToggle = projectDock_->menuAction();
    projectToggle->setShortcut(QKeySequence(Qt::ALT | Qt::Key_1));
    view->addAction(projectToggle);
    toolWindows_->link(QStringLiteral("find"), addAction(view, tr("Find"), QKeySequence(Qt::ALT | Qt::Key_3), [this] { showToolPanel(search_); }));
    toolWindows_->link(QStringLiteral("run"), addAction(view, tr("Run"), QKeySequence(Qt::ALT | Qt::Key_4), [this] { showToolPanel(run_); }));
    toolWindows_->link(QStringLiteral("debug"), addAction(view, tr("Debug"), QKeySequence(Qt::ALT | Qt::Key_5), [this] { showToolPanel(debugPanel_); }));
    toolWindows_->link(QStringLiteral("problems"),
                       addAction(view, tr("Problems"), QKeySequence(Qt::ALT | Qt::Key_6), [this] { showToolPanel(problems_); }));
    toolWindows_->link(QStringLiteral("usages"), addAction(view, tr("Usages"), QKeySequence(), [this] { showToolPanel(usages_); }));
    toolWindows_->link(QStringLiteral("log"), addAction(view, tr("Log"), QKeySequence(), [this] { showToolPanel(log_); }));
    toolWindows_->link(QStringLiteral("terminal"),
                       addAction(view, tr("Terminal"), QKeySequence(Qt::ALT | Qt::Key_F12), [this] { toggleTerminal(); }));
    addAction(view, tr("Python Console"), QKeySequence(), [this] { openPythonConsole(); });
    addAction(view, tr("Hide Tool Panel"), QKeySequence(Qt::SHIFT | Qt::Key_Escape), [this] { hideToolPanel(); });
    addAction(view, tr("Hide All Tool Windows"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F12), [this] { toggleAllToolWindows(); });
    view->addSeparator();
    addAction(view, tr("Open in Browser"), QKeySequence(Qt::ALT | Qt::Key_F2), [this] { openInBrowser(); });
    addAction(view, tr("Web Browser"), QKeySequence(), [this] { openWebBrowser(); });
    QMenu* markdown = view->addMenu(tr("Markdown Preview"));
    const auto setMarkdownLayout = [this](MarkdownPane::ViewLayout layout) {
        if (auto* pane = qobject_cast<MarkdownPane*>(tabs_->currentWidget())) {
            pane->setViewLayout(layout);
        }
    };
    addAction(markdown, tr("Editor Only"), QKeySequence(), [setMarkdownLayout] { setMarkdownLayout(MarkdownPane::ViewLayout::EditorOnly); });
    addAction(markdown, tr("Editor and Preview"), QKeySequence(), [setMarkdownLayout] { setMarkdownLayout(MarkdownPane::ViewLayout::Split); });
    addAction(markdown, tr("Preview Only"), QKeySequence(), [setMarkdownLayout] { setMarkdownLayout(MarkdownPane::ViewLayout::PreviewOnly); });
    addCodeToolWindowActions(view);
    addNotificationActions(view);
    view->addSeparator();
    addEditorViewActions(view);
    addAppearanceMenu(view, this);
    editing_->addViewMenuActions(view);
    navigation_->addViewMenuActions(view);
    addEditorTabActions(view);
}

void MainWindow::createHelpMenu() {
    QMenu* help = menuBar()->addMenu(tr("&Help"));
    addAction(help, tr("Check for Updates…"), QKeySequence(), [this] { updates_->checkNow(); });
    addAction(help, tr("Show Crash Reports"), QKeySequence(), [this] {
        const QString folder = RecoveryController::reportFolder();
        if (QFileInfo(folder).isDir()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
        } else {
            statusBar()->showMessage(tr("There are no crash reports"), kStatusMessageMs);
        }
    });
    addAction(help, tr("About JEditor Native"), QKeySequence(), [this] {
        QMessageBox::about(this, tr("About JEditor Native"),
                           tr("JEditor Native %1\nQt %2\n\nA lightweight Python IDE written in C++.")
                               .arg(QStringLiteral(JEDITOR_VERSION), QString::fromLatin1(qVersion())));
    });
}

void MainWindow::createStatusBar() {
    statusBar()->setMinimumHeight(scaled(kStatusBarHeight));
    positionLabel_ = new ElidingLabel(this);
    serverLabel_ = new ElidingLabel(this);
    problemsLabel_ = new ElidingLabel(this);
    memoryLabel_ = new ElidingLabel(this);
    statusBar()->addWidget(git_->statusWidget());
    statusBar()->addWidget(serverLabel_, 1);
    auto* tasks = new TaskIndicator(this);
    statusBar()->addPermanentWidget(tasks);
    tasks->setVisible(!BackgroundTasks::instance().active().isEmpty());
    statusBar()->addPermanentWidget(takeOverButton_);
    takeOverButton_->hide();
    statusBar()->addPermanentWidget(agentStatus_);
    statusBar()->addPermanentWidget(agentLimitStrip_);
    statusBar()->addPermanentWidget(mcpStatus_);
    updateMcpStatus();
    statusBar()->addPermanentWidget(problemsLabel_);
    statusBar()->addPermanentWidget(positionLabel_);
    editing_->addStatusWidgets(statusBar());
    statusBar()->addPermanentWidget(memoryLabel_);
    addNotificationBell();
    for (QLabel* label : {serverLabel_, problemsLabel_, positionLabel_, memoryLabel_}) {
        label->setContentsMargins(scaled(kStatusLabelMargin), 0, scaled(kStatusLabelMargin), 0);
    }
    connect(lsp_, &LspManager::statusChanged, serverLabel_, &QLabel::setText);
    connect(problems_, &ProblemsPanel::countsChanged, this, [this](int errors, int warnings) {
        problemsLabel_->setText(tr("%1 errors, %2 warnings").arg(errors).arg(warnings));
    });
    memoryLabel_->setObjectName("MemoryIndicator");
    QTimer::singleShot(kInitialSampleMs, this, &MainWindow::updateMemoryLabel);
}

void MainWindow::updateMemoryLabel() {
    // 完成後才計時下一次取樣，避免系統忙碌時堆積工作。
    // Start the next interval on completion. A busy system never accumulates pending samples.
    auto* watcher = new QFutureWatcher<MemorySample>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const auto sample = watcher->result();
        watcher->deleteLater();
        const auto total = formatMegabytes(sample.total());
        auto details = tr("Editor  %1").arg(formatMegabytes(sample.editor));
        if (sample.includesChildren) {
            details += u'\n' + tr("Child processes (%1)  %2").arg(sample.children).arg(formatMegabytes(sample.childBytes));
            details += u'\n' + tr("Sum of working sets. Shared pages can be counted more than once.");
        }
        if (sample.incomplete) {
            details += u'\n' + tr("Some child processes could not be measured.");
        }
        memoryLabel_->setText(sample.incomplete ? tr("≥ %1").arg(total) : total);
        memoryLabel_->setToolTip(details);
        memoryLabel_->setAccessibleName(details);
        QTimer::singleShot(kMemoryRefreshMs, this, &MainWindow::updateMemoryLabel);
    });
    watcher->setFuture(QtConcurrent::run(&sampleMemory));
}

void MainWindow::showToolPanel(QWidget* panel) {
    if (!toolWindows_->reveal(panel)) {
        tabs_->setCurrentWidget(panel);
        panel->setFocus();
    }
}

void MainWindow::toggleTerminal() {
    // 像 PyCharm 的 Alt+F12：終端機有焦點時收起來回到編輯器，否則打開並聚焦
    // Like PyCharm's Alt+F12: hide the terminal and return to the editor when it has focus,
    // otherwise show and focus it.
    const bool terminalFocused = terminal_->isAncestorOf(QApplication::focusWidget());
    if (toolWindows_->isShowing(terminal_) && terminalFocused) {
        toolWindows_->conceal(terminal_);
        if (CodeEditor* editor = currentEditor()) {
            editor->setFocus();
        }
        return;
    }
    showToolPanel(terminal_);
    terminal_->focusTerminal();
}

void MainWindow::openPythonConsole() {
    QString interpreter = openSettings()->value(settings_keys::kInterpreter).toString();
    if (interpreter.isEmpty()) {
        interpreter = findPythonInterpreter(projectRoot_);
    }
    if (interpreter.isEmpty()) {
        offerPythonSetup(tr("Python Console"));
        return;
    }
    showToolPanel(terminal_);
    const QString directory = projectRoot_.isEmpty() ? QDir::currentPath() : projectRoot_;
    const auto isFile = [](const QString& path) { return QFileInfo(path).isFile(); };
    const QProcessEnvironment environment =
        activatedEnvironment(QProcessEnvironment::systemEnvironment(), projectRoot_, isFile);
    // 主控台旁有變數窗格，整頁一起放進終端機面板 / The console has its variables pane beside it, so the whole
    // page goes into the Terminal panel.
    auto* page = new PythonConsolePage(terminal_);
    terminal_->addCommandPage(page, page->terminal(), tr("Python Console"));
    page->start(interpreter, directory, environment);
    pythonConsole_ = page->terminal();
}

void MainWindow::appendLog(const QString& text) {
    log_->appendPlainText(text.trimmed());
}

void MainWindow::startWith(const QString& target) {
    start({target.isEmpty() ? QString() : QFileInfo(target).absoluteFilePath(), 0, false});
}

void MainWindow::start(const LaunchRequest& request) {
    const QFileInfo info(request.path);
    const bool requested = !request.path.isEmpty() && info.exists();
    const QString previous = requested ? QString() : openSettings()->value(settings_keys::kLastProject).toString();
    const bool welcome = !requested && !shouldOpenLastProject(previous);
    restoreLayout(!welcome);
    // 在背景啟動時不問問題；備份會留到下次正常啟動 / A start in the background asks nothing. Backups stay for the next normal start.
    if (!request.background) {
        recovery_->offerRecovery();
    }
    updates_->scheduleAutomaticCheck();
    if (welcome) {
        showWelcome();
    } else if (requested) {
        openProject(info.isDir() ? request.path : findProjectRoot(info.absolutePath()), [this, request] { showRequested(request); });
    } else {
        restoreSession(previous);
    }
}

void MainWindow::showRequested(const LaunchRequest& request) {
    if (QFileInfo(request.path).isFile()) {
        openFile(request.path);
        if (request.line > 0) {
            openLocation(request.path, {request.line - 1, 0});
        }
    }
    if (request.review) {
        showReview();
    }
}

void MainWindow::answer(const LaunchRequest& request) {
    if (!request.mcpPipe.isEmpty()) {
        mcpBridge()->join(request.mcpPipe);
        return;
    }
    if (request.background) {
        return;
    }
    if (!request.terminal.isEmpty() && (arriveAtAgent(request.terminal, request.turn) || !request.turn.isEmpty())) {
        return;
    }
    bringToFront();
    showRequested(request);
}

void MainWindow::openProject(const QString& root, std::function<void()> opened) {
    if (!confirmLeaveProject([this, root, opened] { openProject(root, opened); })) {
        return;
    }
    hideWelcome(root);
    leaveProject();
    projectRoot_ = QDir::cleanPath(root);
    loadBreakpoints();
    QDir::setCurrent(projectRoot_);
    const std::unique_ptr<QSettings> settings = openSettings();
    fileIndex_->setLayout(ProjectLayout::load(projectRoot_));
    git_->setProjectRoot(projectRoot_);
    editing_->setProjectRoot(projectRoot_);
    navigation_->setProjectRoot(projectRoot_);
    // 終端機在專案資料夾開，並啟用專案的虛擬環境 / Terminals open in the project with its venv activated.
    updateTerminalContext();
    projectDock_->setWindowTitle(QFileInfo(projectRoot_).fileName());
    settings->setValue(settings_keys::kRecentProjects,
                       pushRecent(settings->value(settings_keys::kRecentProjects).toStringList(), projectRoot_, kRecentLimit));
    updateWindowTitle();
    loadRunConfigs();
    restoreProjectSession();
    openAgentPanelAtStart();
    offerInterruptedAgents();
    announceDevContainer();
    if (opened) {
        opened();
    }
}

void MainWindow::updateTerminalContext() {
    terminal_->setContext(projectRoot_, environmentFor(projectRoot_));
}

QProcessEnvironment MainWindow::environmentFor(const QString& folder) {
    return activatedEnvironment(QProcessEnvironment::systemEnvironment(), folder, [](const QString& path) { return QFileInfo(path).isFile(); });
}

QList<CodeEditor*> MainWindow::editors() const {
    QList<CodeEditor*> result;
    for (int i = 0; i < tabs_->count(); ++i) {
        if (CodeEditor* editor = MarkdownPane::editorIn(tabs_->widget(i))) {
            result.append(editor);
        }
    }
    return result;
}

CodeEditor* MainWindow::currentEditor() const {
    // 焦點在分割群組時，作用中的是那裡的檢視 / With the focus in the split group, its view is the current editor.
    if (CodeEditor* view = split_ != nullptr ? split_->activeView() : nullptr) {
        return view;
    }
    return MarkdownPane::editorIn(tabs_->currentWidget());
}

EditorLsp* MainWindow::currentLsp() const {
    CodeEditor* editor = currentEditor();
    return editor != nullptr ? editor->findChild<EditorLsp*>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
}

CodeEditor* MainWindow::editorForPath(const QString& path) const {
    const QString key = pathKey(path);
    for (CodeEditor* editor : editors()) {
        if (pathKey(editor->filePath()) == key) {
            return editor;
        }
    }
    return nullptr;
}

void MainWindow::attachFileTools(CodeEditor* editor) {
    if (editor->isReadOnly()) {
        return;
    }
    recovery_->attach(editor);
    pluginCommands_->attachEditor(editor);
    editor->setBreakpointStore(breakpoints_);
    if (pathKey(editor->filePath()) == pathKey(executionPath_)) {
        editor->setExecutionLine(executionLine_);
    }
    EditorLsp* lsp = nullptr;
    if (!editor->isLargeFile()) {
        lsp = new EditorLsp(editor, lsp_);
        connect(editor, &CodeEditor::largeFileModeEntered, lsp, &QObject::deleteLater);
        git_->attachEditor(editor);
        connect(lsp, &EditorLsp::locationRequested, this, &MainWindow::openLocation);
        connect(lsp, &EditorLsp::workspaceEditRequested, this, &MainWindow::applyWorkspaceEdit);
        connect(lsp, &EditorLsp::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
    }
    attachEditorIntelligence(editor, lsp);
    // 導覽的按鍵處理要比即時範本先裝：事件過濾器是後裝的先跑，範本的 Tab 才能優先
    // Navigation key handling installs before live templates: the last filter installed runs first,
    // so a template's Tab wins.
    navigation_->attachEditor(editor);
    editing_->attachEditor(editor, lsp);
    if (lsp) {
        decorations_->attach(editor, lsp);
        attachPythonAssists(editor);
    }
    attachCoverage(editor);
}

CodeEditor* MainWindow::openFile(const QString& path) {
    if (CodeEditor* existing = editorForPath(path)) {
        tabs_->setCurrentWidget(MarkdownPane::pageFor(existing));
        existing->setFocus();
        return existing;
    }
    const QFileInfo info(path);
    if (!info.isFile()) {
        statusBar()->showMessage(tr("File not found: %1").arg(path), kStatusMessageMs);
        return nullptr;
    }
    if (search_) {
        search_->openingFile(info.absoluteFilePath());
    }
    if (refactor_) {
        refactor_->openingFile(info.absoluteFilePath());
    }
    for (auto* job : std::as_const(workspaceJobs_)) {
        job->openingFile(info.absoluteFilePath());
    }
    if (openNonTextFile(info)) {
        return nullptr;
    }
    if (info.size() > kMaxOpenFileSize) {
        QMessageBox::warning(this, tr("Open File"), tr("%1 is too large to open.").arg(info.fileName()));
        return nullptr;
    }
    auto* editor = new CodeEditor(tabs_);
    connect(editor, &CodeEditor::diskSnapshot, this, [this](const QString& file, const QByteArray& bytes) {
        if (localHistory_) {
            localHistory_->recordAsync(file, bytes);
        }
    });
    editor->setIndentOnPaste(openSettings()->value(QLatin1StringView(kIndentOnPasteKey), true).toBool());
    QString error;
    if (!editor->loadFile(info.absoluteFilePath(), &error)) {
        delete editor;
        QMessageBox::warning(this, tr("Open File"), tr("Could not open %1: %2").arg(path, error));
        return nullptr;
    }
    applyEditorConfig(editor);
    wireEditor(editor);
    // Markdown 分頁多一個預覽窗格；其他語言的分頁就是編輯器本身，不多花記憶體
    // A Markdown tab gets a preview pane; other tabs hold the editor itself and cost nothing extra.
    QWidget* page = editor;
    if (editor->languageId() == "markdown" && !editor->isLargeFile()) {
        auto* pane = new MarkdownPane(editor, tabs_);
        connect(pane, &MarkdownPane::fileLinkActivated, this, [this](const QString& target) { openFile(target); });
        page = pane;
    }
    const int index = tabs_->addTab(page, fileIcon(editor->displayName()), editor->displayName());
    tabs_->setTabToolTip(index, editor->filePath());
    tabs_->setCurrentIndex(index);
    editor->setFocus();
    recentFiles_ = pushRecent(recentFiles_, editor->filePath(), kRecentLimit);
    fileWatcher_->addPath(editor->filePath());
    enforceTabLimit();
    return editor;
}

bool MainWindow::openNonTextFile(const QFileInfo& info) {
    // 圖片在分頁裡看，音訊與影片交給播放器，筆記本有自己的視窗；都不當成文字開
    // Images open in a viewer tab, audio and video in the player and notebooks in their own window; none opens
    // as text.
    const QString path = info.absoluteFilePath();
    if (!openingAsText_ && ImageViewer::isImageFile(path)) {
        openImage(path);
    } else if (MediaPlayerClient::isMediaFile(path)) {
        openMedia(path);
    } else if (info.suffix().compare("ipynb", Qt::CaseInsensitive) == 0) {
        NotebookWindow::open(path, projectInterpreter());
    } else {
        return false;
    }
    recentFiles_ = pushRecent(recentFiles_, path, kRecentLimit);
    return true;
}

void MainWindow::wireEditor(CodeEditor* editor) {
    connect(editor, &CodeEditor::ownChangesSaved, this, &MainWindow::recordOwnChanges);
    connect(editor, &CodeEditor::fileLoaded, this, [this, editor] { updateTabTitle(editor); });
    connect(editor, &CodeEditor::fileError, this, [this](const QString& message) {
        statusBar()->showMessage(message, kStatusMessageMs);
    });
    connect(editor, &CodeEditor::largeFileModeEntered, this, [editor] {
        editor->setDiagnostics({});
        editor->setLineChanges({});
    });
    if (editor->isLoading()) {
        auto* activation = new QObject(editor);
        connect(editor, &CodeEditor::fileLoaded, activation, [this, editor, activation] {
            if (!editor->isReadOnly()) {
                activation->deleteLater();
                attachFileTools(editor);
            }
        });
    } else {
        attachFileTools(editor);
    }
    connect(editor->document(), &QTextDocument::modificationChanged, this, [this, editor] {
        if (!editor->isLoading()) {
            updateTabTitle(editor);
        }
    });
    connect(editor, &CodeEditor::gutterMenuRequested, this,
            [this, editor](int line, const QPoint& globalPos) { showGutterMenu(editor, line, globalPos); });
    connect(editor, &CodeEditor::cursorMoved, this, [this, editor](int line, int column) {
        if (!editor->isLoading() && editor == currentEditor()) {
            positionLabel_->setText(tr("Ln %1, Col %2").arg(line + 1).arg(column + 1));
            lastPlace_ = {editor->filePath(), line, column};
        }
    });
}

void MainWindow::openLocation(const QString& path, const LspPosition& position) {
    recordCurrentPlace();
    if (CodeEditor* editor = openFile(path)) {
        editor->goTo(position);
    }
}

void MainWindow::onCurrentTabChanged() {
    CodeEditor* editor = currentEditor();
    // 換分頁也算一次跳轉：記下離開的位置 / Switching tabs is a jump too: remember the place being left.
    if (!navigating_ && lastEditor_ != nullptr && lastEditor_ != editor) {
        history_.record(lastPlace_);
    }
    lastEditor_ = editor;
    if (editor != nullptr) {
        tabActivation_.insert(editor, ++activationCounter_);
        lastPlace_ = currentPlace();
    }
    findBar_->setEditor(editor);
    editing_->setCurrentEditor(editor);
    structure_->setEditor(editor, currentLsp());
    if (editor != nullptr) {
        const auto position = editor->lspPosition(editor->textCursor().position());
        positionLabel_->setText(tr("Ln %1, Col %2").arg(position.line + 1).arg(position.character + 1));
    } else {
        positionLabel_->clear();
    }
    updateWindowTitle();
}

void MainWindow::updateTabTitle(CodeEditor* editor) {
    const int index = tabs_->indexOf(MarkdownPane::pageFor(editor));
    if (index < 0) {
        return;
    }
    const QString marker = editor->isPaged() ? QStringLiteral(" · ") + tr("Read-only")
                          : editor->document()->isModified() ? QStringLiteral(" *") : QString();
    tabs_->setTabText(index, editor->displayName() + marker);
    if (!isPinned(editor)) {
        tabs_->setTabIcon(index, fileIcon(editor->displayName()));
    }
    tabs_->setTabToolTip(index, editor->filePath());
    updateWindowTitle();
}

void MainWindow::updateWindowTitle() {
    QStringList parts;
    if (CodeEditor* editor = currentEditor()) {
        parts.append(editor->displayName());
    }
    if (!projectRoot_.isEmpty()) {
        parts.append(QFileInfo(projectRoot_).fileName());
    }
    parts.append(QStringLiteral("JEditor Native"));
    setWindowTitle(parts.join(QStringLiteral(" — ")));
}

bool MainWindow::saveEditor(CodeEditor* editor) {
    if (editor == nullptr) {
        return true;
    }
    if (editor->isSaving()) {
        statusBar()->showMessage(tr("Saving files in the background…"), kStatusMessageMs);
        return false;
    }
    if (editor->isReadOnly()) {
        statusBar()->showMessage(tr("This document is not available for saving."), kStatusMessageMs);
        return false;
    }
    QString path = editor->filePath();
    if (path.isEmpty()) {
        path = QFileDialog::getSaveFileName(this, tr("Save As"), projectRoot_);
        if (path.isEmpty()) {
            return false;
        }
    }
    QString error;
    if (!editor->saveAs(path, &error)) {
        QMessageBox::warning(this, tr("Save"), tr("Could not save %1: %2").arg(path, error));
        return false;
    }
    updateTabTitle(editor);
    return true;
}

bool MainWindow::saveAll(std::function<void()> resume) {
    return saveEditors(editors(), std::move(resume));
}

bool MainWindow::saveEditors(const QList<CodeEditor*>& targets, std::function<void()> resume) {
    bool ok = true;
    for (CodeEditor* editor : targets) {
        if (!editor->isSaving() && editor->document()->isModified()) {
            ok = saveEditor(editor) && ok;
        }
    }
    return ok && awaitSaves(targets, std::move(resume));
}

bool MainWindow::awaitSaves(const QList<CodeEditor*>& targets, std::function<void()> resume) {
    auto pending = std::make_shared<QSet<CodeEditor*>>();
    QList<QPointer<CodeEditor>> guarded;
    for (CodeEditor* editor : targets) {
        guarded.append(editor);
        if (editor->isSaving()) {
            pending->insert(editor);
        }
    }
    if (pending->isEmpty()) {
        return true;
    }
    if (!resume) {
        statusBar()->showMessage(tr("Saving files in the background…"), kStatusMessageMs);
        return false;
    }
    // 執行、除錯、關閉等操作必須等所有存檔成功，也不能沿用已關閉的分頁或其他專案。
    // Run, debug and close depend on every write succeeding in the same project with the same tabs.
    auto* gate = new QObject(this);
    for (CodeEditor* editor : std::as_const(*pending)) {
        connect(editor, &QObject::destroyed, gate, &QObject::deleteLater);
        connect(editor, &CodeEditor::saveFinished, gate, [this, gate, guarded, pending, editor, root = projectRoot_, resume](bool ok) {
            if (!ok) {
                pending->clear();
                gate->deleteLater();
                return;
            }
            if (!pending->remove(editor) || !pending->isEmpty()) {
                return;
            }
            QTimer::singleShot(0, gate, [this, gate, root, guarded, resume] {
                gate->deleteLater();
                const auto open = editors();
                if (root == projectRoot_ && std::all_of(guarded.cbegin(), guarded.cend(), [&open](const auto& item) {
                        return item && open.contains(item.data());
                    })) {
                    resume();
                }
            });
        });
    }
    return false;
}

bool MainWindow::confirmClose(const QList<CodeEditor*>& toClose, const std::function<void()>& resume) {
    IntegrationDraftDialog::cancelApplying(this, toClose);
    if (!awaitSaves(toClose, resume)) {
        return false;
    }
    QStringList names;
    for (CodeEditor* editor : toClose) {
        if (editor->document()->isModified()) {
            names.append(editor->displayName());
        }
    }
    if (names.isEmpty()) {
        return true;
    }
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, tr("Unsaved Changes"), tr("Save changes to %1?").arg(names.join(QStringLiteral(", "))),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save) {
        return saveEditors(toClose, resume);
    }
    return answer == QMessageBox::Discard;
}

void MainWindow::requestCloseTabs(const QList<CodeEditor*>& targets) {
    if (confirmClose(targets, [this, targets] { requestCloseTabs(targets); })) {
        closeTabs(targets);
    }
}

void MainWindow::closeTab(int index) {
    if (CodeEditor* editor = MarkdownPane::editorIn(tabs_->widget(index))) {
        requestCloseTabs({editor});
    } else if (auto* viewer = qobject_cast<ImageViewer*>(tabs_->widget(index))) {
        // 關掉就釋放圖片的記憶體 / Closing releases the image's memory.
        tabs_->removeTab(index);
        viewer->deleteLater();
    } else {
        dockToolTab(tabs_->widget(index), true);
    }
}

void MainWindow::newFile() {
    const QString path = QFileDialog::getSaveFileName(this, tr("New File"), projectRoot_);
    if (path.isEmpty()) {
        return;
    }
    QSaveFile file(path);
    if (!QFileInfo::exists(path) && (!file.open(QIODevice::WriteOnly) || !file.commit())) {
        QMessageBox::warning(this, tr("New File"), tr("Could not create %1: %2").arg(path, file.errorString()));
        return;
    }
    openFile(path);
}

void MainWindow::openFileDialog() {
    const QStringList paths = QFileDialog::getOpenFileNames(this, tr("Open File"), projectRoot_);
    for (const QString& path : paths) {
        openFile(path);
    }
}

void MainWindow::openFolderDialog() {
    const QString root = QFileDialog::getExistingDirectory(this, tr("Open Folder"), projectRoot_);
    if (!root.isEmpty()) {
        openProject(root);
    }
}

void MainWindow::goToFile() {
    if (!fileIndex_->isReady() && !fileIndex_->isIndexing()) {
        statusBar()->showMessage(tr("No files indexed. Use Force Refresh to rebuild the index."), kStatusMessageMs);
        return;
    }
    auto* dialog = new QuickOpenDialog(this, tr("Go to file"));
    dialog->setTabs({tr("Project"), tr("Sources"), tr("Tests")});
    const auto load = [this, dialog] {
        if (!fileIndex_->isReady()) {
            return;
        }
        const auto scope = static_cast<ProjectScope>(dialog->currentTab());
        const QStringList files = fileIndex_->files(scope);
        dialog->setSource({static_cast<int>(files.size()), true,
                           [files](int i, bool) { return files.at(i); },
                           [files, root = QDir(fileIndex_->root())](int i) {
                               const QString& path = files.at(i);
                               return QuickItem{QFileInfo(path).fileName(), path, QDir::cleanPath(root.filePath(path)), true};
                           }});
    };
    connect(dialog, &QuickOpenDialog::tabChanged, dialog, load);
    connect(fileIndex_, &FileIndex::rebuilding, dialog, &QDialog::reject);
    if (fileIndex_->isReady()) {
        load();
    } else {
        dialog->setItems({{tr("Still indexing project files…"), {}, {}}});
        connect(fileIndex_, &FileIndex::ready, dialog, load, Qt::SingleShotConnection);
        connect(fileIndex_, &FileIndex::cancelled, dialog, &QDialog::reject);
    }
    const auto open = [this, dialog](const QVariant& value, bool split) {
        const auto position = parseFileQuery(dialog->query()).position;
        CodeEditor* editor = openFile(value.toString());
        if (editor && split) {
            editor = split_->openView(editor, split_->isSplit() ? split_->orientation() : Qt::Horizontal);
        }
        if (editor && position) {
            editor->goTo(*position);
        }
    };
    connect(dialog, &QuickOpenDialog::chosen, this, [open](const QVariant& value) { open(value, false); });
    connect(dialog, &QuickOpenDialog::chosenAlternate, this, [open](const QVariant& value) { open(value, true); });
    dialog->popup();
}

void MainWindow::recentFiles() {
    auto* dialog = new QuickOpenDialog(this, tr("Recent files"));
    QList<QuickItem> items;
    const QDir root(projectRoot_);
    for (const QString& path : recentFiles_) {
        if (QFileInfo::exists(path)) {
            items.append({QFileInfo(path).fileName(), root.relativeFilePath(path), path});
        }
    }
    dialog->setKeepOrder(true);
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) { openFile(value.toString()); });
    connect(dialog, &QuickOpenDialog::chosenAlternate, this, [this](const QVariant& value) { openInRightSplit(value.toString()); });
    dialog->popup();
}

void MainWindow::goToLine() {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr) {
        return;
    }
    recordCurrentPlace();
    bool accepted = false;
    const QString current = QStringLiteral("%1").arg(editor->textCursor().blockNumber() + 1);
    const QString answer = QInputDialog::getText(this, tr("Go to Line"), tr("[Line] [:column]:"), QLineEdit::Normal,
                                                 current, &accepted);
    if (!accepted) {
        return;
    }
    const QStringList parts = answer.split(u':');
    const int line = parts.value(0).trimmed().toInt();
    const int column = parts.value(1).trimmed().toInt();
    if (line > 0) {
        editor->goTo({line - 1, std::max(0, column - 1)});
    }
}

void MainWindow::fileStructure() {
    EditorLsp* lsp = currentLsp();
    if (lsp == nullptr) {
        return;
    }
    const QPointer<CodeEditor> editor = currentEditor();
    lsp->requestSymbols([this, editor](const QList<SymbolEntry>& symbols) {
        if (editor == nullptr) {
            return;
        }
        auto* dialog = new QuickOpenDialog(this, tr("File structure"));
        QList<QuickItem> items;
        for (const SymbolEntry& symbol : symbols) {
            const QString indent(symbol.depth * 2, u' ');
            items.append({indent + symbol.name, symbolKindName(symbol.kind),
                          QVariantList{symbol.position.line, symbol.position.character}});
        }
        dialog->setKeepOrder(true);
        dialog->setItems(std::move(items));
        connect(dialog, &QuickOpenDialog::chosen, this, [this, editor](const QVariant& value) {
            const QVariantList position = value.toList();
            recordCurrentPlace();
            if (editor != nullptr && position.size() == 2) {
                editor->goTo({position[0].toInt(), position[1].toInt()});
            }
        });
        dialog->popup();
    });
}

void MainWindow::findAction() {
    auto* dialog = new QuickOpenDialog(this, tr("Find action"));
    QList<QuickItem> items;
    for (QAction* menuAction : menuBar()->actions()) {
        QMenu* menu = menuAction->menu();
        if (menu == nullptr) {
            continue;
        }
        const QString menuName = menuAction->text().remove(u'&');
        for (QAction* action : menu->actions()) {
            if (action->isSeparator() || action->text().isEmpty()) {
                continue;
            }
            const QString name = action->text().remove(u'&').section(u'\t', 0, 0);
            const QString shortcut = action->shortcut().toString(QKeySequence::NativeText);
            items.append({name, shortcut.isEmpty() ? menuName : QStringLiteral("%1  (%2)").arg(shortcut, menuName),
                          QVariant::fromValue(static_cast<QObject*>(action))});
        }
    }
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [](const QVariant& value) {
        if (auto* action = qobject_cast<QAction*>(value.value<QObject*>())) {
            // 等選單對話框關掉再執行，焦點才會回到編輯器
            // Trigger once the popup has closed, so focus is back in the editor.
            QTimer::singleShot(0, action, &QAction::trigger);
        }
    });
    dialog->popup();
}

void MainWindow::runCurrentFile() {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr || editor->languageId() != "python") {
        statusBar()->showMessage(tr("Open a Python file to run it"), kStatusMessageMs);
        return;
    }
    runFile(editor->filePath());
}

void MainWindow::runFile(const QString& path) {
    runConfig(configForFile(path));
}

void MainWindow::showUsages(const QString& title, const QList<LspLocation>& locations) {
    usages_->display(title, locations);
}

void MainWindow::applyWorkspaceEdit(const WorkspaceEdits& edits) {
    applyServerWorkspaceEdit(edits, {});
}

void MainWindow::applyServerWorkspaceEdit(const WorkspaceEdits& edits, WorkspaceEditReply reply) {
    connect(startWorkspaceEdit(edits, std::move(reply)), &ReplaceJob::written, this, &MainWindow::recordOwnChanges);
}

ReplaceJob* MainWindow::startWorkspaceEdit(const WorkspaceEdits& edits, WorkspaceEditReply reply) {
    auto* job = new ReplaceJob(this);
    workspaceJobs_.insert(job);
    connect(fileIndex_, &FileIndex::projectChanged, job, &ReplaceJob::cancel);
    connect(job, &ReplaceJob::finished, this,
            [this, job, reply = std::move(reply)](int count, const QStringList& skipped, bool cancelled) {
        workspaceJobs_.remove(job);
        job->deleteLater();
        if (reply) {
            reply(!cancelled && skipped.isEmpty());
        }
        if (cancelled) {
            statusBar()->showMessage(tr("Cancelled after changing %n file(s)", nullptr, count), kStatusMessageMs);
        } else if (!skipped.isEmpty()) {
            statusBar()->showMessage(tr("Changed %1 files, skipped %2. See Log.").arg(count).arg(skipped.size()), kStatusMessageMs);
            appendLog(tr("Could not write:\n%1").arg(skipped.join(u'\n')));
        } else {
            statusBar()->showMessage(tr("Changed %n file(s)", nullptr, count), kStatusMessageMs);
        }
    });
    job->startWorkspace(edits, editors(), [this](const QString& path) { return editorForPath(path); });
    return job;
}

void MainWindow::restoreLayout(bool openingProject) {
    const std::unique_ptr<QSettings> settings = openSettings();
    // Qt 還原分頁時就要有代理停駐窗，才能保留原來選取的分頁。
    // Qt needs the Agents dock when it restores the tab group to keep the selected tab.
    const QByteArray state = settings->value(settings_keys::kWindowState).toByteArray();
    if (openingProject && !state.isEmpty() && settings->value(settings_keys::kAgentsOpen, true).toBool()) {
        showAgentPanel(false);
    }
    // 先還原版面。若已設為最大化或全螢幕，Qt 可能在顯示時重套專案調整前的舊停駐區。
    // Restore docks before geometry. Otherwise Qt can replay a maximized or full-screen layout
    // on show with stale dock entries from before the project's changes.
    const bool restored = restoreState(state);
    if (!restoreGeometry(settings->value(settings_keys::kWindowGeometry).toByteArray())) {
        // 第一次啟動或舊尺寸不再適用時置中 / Centre the window on first use or if the old geometry no longer fits.
        if (const QScreen* screen = QGuiApplication::primaryScreen()) {
            const QRect available = screen->availableGeometry();
            const QSize size(static_cast<int>(available.width() * kFirstRunScreenShare),
                             static_cast<int>(available.height() * kFirstRunScreenShare));
            setGeometry(QStyle::alignedRect(Qt::LeftToRight, Qt::AlignCenter, size, available));
            // 視窗尺寸失效時，工具版面仍可能有效。「專案」的預設寬度會連帶改變同組的「代理」。
            // A saved layout can outlive the window geometry. Resizing Project also resizes Agents in the same tab group.
            if (!restored) {
                resizeDocks({projectDock_}, {static_cast<int>(size.width() * kFirstRunProjectShare)}, Qt::Horizontal);
                resizeDocks({toolWindows_->homeOf(run_)}, {static_cast<int>(size.height() * kFirstRunBottomShare)}, Qt::Vertical);
            }
        }
    }
    if (openingProject && restored && !isVisible() && (isMaximized() || isFullScreen()) && screen()) {
        // 小於最小尺寸的螢幕要先算出版面，再讓系統把視窗縮到螢幕內。
        // On very small screens let the window system fit the window after Qt sets its minimum.
        const QSize available = isFullScreen() ? screen()->size() : screen()->availableSize();
        const QSize minimum = minimumSizeHint();
        if (minimum.width() <= available.width() && minimum.height() <= available.height()) {
            new InitialDockLayout(this);
        }
    }
    const QStringList deferred = settings->value(settings_keys::kDeferredDocks).toStringList();
    for (const auto& name : deferred) {
        if (auto* dock = findChild<ToolDock*>(name, Qt::FindDirectChildrenOnly); dock && dock->isFloating()) {
            dock->show();
        }
    }
    recentFiles_ = settings->value(settings_keys::kRecentFiles).toStringList();
}

void MainWindow::restoreSession(const QString& root) {
    openProject(root);
    // 舊版只存一份全域的開啟檔案清單；專案自己還沒有紀錄時沿用它
    // Older versions kept one global list of open files; use it while the project has none of its own.
    if (tabs_->count() == 0) {
        for (const QString& path : openSettings()->value(settings_keys::kOpenFiles).toStringList()) {
            if (QFileInfo(path).isFile()) {
                openFile(path);
            }
        }
    }
}

void MainWindow::saveSession() {
    const std::unique_ptr<QSettings> settings = openSettings();
    settings->setValue(settings_keys::kWindowGeometry, saveGeometry());
    settings->setValue(settings_keys::kWindowState, layoutToSave());
    // Qt 會把跟著主視窗暫時隱藏的浮動工具存成關閉，另記下仍要顯示的工具。
    // Qt saves floating tools hidden with their owner as closed. Remember which ones should return.
    QStringList deferred;
    for (const auto* dock : findChildren<ToolDock*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (dock->isHidden() && dock->isOpen()) {
            deferred.append(dock->objectName());
        }
    }
    if (deferred.isEmpty()) {
        settings->remove(settings_keys::kDeferredDocks);
    } else {
        settings->setValue(settings_keys::kDeferredDocks, deferred);
    }
    settings->setValue(settings_keys::kLastProject, projectRoot_);
    settings->setValue(settings_keys::kRecentFiles, recentFiles_);
    saveBreakpoints();
    QStringList open;
    for (CodeEditor* editor : editors()) {
        if (!editor->filePath().isEmpty()) {
            open.append(editor->filePath());
        }
    }
    settings->setValue(settings_keys::kOpenFiles, open);
}

bool MainWindow::confirmLeaveProject(const std::function<void()>& resume, bool closingWindow) {
    afterCommentSave_ = {};
    const auto writing = [this, &resume] {
        if (!comments_->saving()) {
            return false;
        }
        afterCommentSave_ = resume;
        statusBar()->showMessage(tr("Saving review comments…"), kStatusMessageMs);
        return true;
    };
    // 確認對話框開著時也可能收到回覆 / A reply may arrive while another confirmation is open.
    if (writing() || !confirmClose(editors(), resume) || (handoff_ && !handoff_->canCloseTransfer()) ||
        (workflows_ && !workflows_->canLeave()) ||
        !IntegrationDraftDialog::closeUnder(this) || (!closingWindow && !confirmStopProjectProcesses()) || writing()) {
        return false;
    }
    if (comments_->localCopy().isEmpty()) {
        return true;
    }
    QMessageBox question(QMessageBox::Warning, tr("Unsaved Review Comments"),
                         tr("Leaving will discard unsaved review comments and replies. Cancel to copy them or retry in Review."),
                         QMessageBox::Discard | QMessageBox::Cancel, this);
    question.setObjectName(QStringLiteral("unsavedReviewComments"));
    question.setDefaultButton(QMessageBox::Cancel);
    if (question.exec() == QMessageBox::Discard) {
        return true;
    }
    showReview();
    return false;
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!confirmLeaveProject([this] { close(); }, true)) {
        event->ignore();
        return;
    }
    flushContextTime();
    saveProjectSession();
    saveSession();
    devContainer_->close();
    event->accept();
}

}  // namespace je
