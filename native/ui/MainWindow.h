#pragma once

#include "core/LspTypes.h"
#include "core/NavigationHistory.h"
#include "core/ClosedTabs.h"
#include "core/Coverage.h"
#include "core/GitWorktrees.h"
#include "core/OwnEdits.h"
#include "core/RunConfig.h"
#include "ui/DebugSession.h"
#include "ui/QuickOpenDialog.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>

class QAction;
class QActionGroup;
class QToolButton;
namespace je {
class PluginCommandManager;
}
class QDockWidget;
class QFileInfo;
class QJsonObject;
class QComboBox;
class QFileSystemWatcher;
class QLabel;
class QMenu;
class QPlainTextEdit;
class QTabWidget;
class QToolBar;

class QJsonArray;
class QSettings;

namespace je {

class EditorDecorations;
class EditorSplitGroups;
class PerfRunner;
struct PerfScript;
struct LaunchRequest;
class ProjectInstance;
class AgentLimitStrip;
class AgentLimitWatch;
class AgentMonitor;
class AgentWatch;
struct ListedAgent;
struct PastConversation;
class AgentPanel;
class AgentHandoffDialog;
struct AgentSession;
struct CrowdedFolder;
struct AgentRequest;
class RecoveryController;
class UpdateChecker;

class BreakpointStore;
class CheckpointQueue;
class ReviewCommentStore;
class CodeEditor;
class DebugPanel;
class EditorLsp;
class FileIndex;
class FindBar;
class GitIntegration;
class UsagePanel;
class ReplaceJob;
class LspManager;
class GitLogPanel;
class LocalHistory;
class ProblemsPanel;
class TerminalWidget;
class EditingTools;
class ToolDock;
class ToolWindows;
struct WorkContext;
struct IssueTask;
struct DeploymentPlan;
struct MirrorOutcome;
class DeploymentQueue;
class DevContainerSession;
class McpBridge;
class CodeQueries;
class SharedDebug;
enum class McpAccess;
class ShareSession;
class MediaPlayerClient;
class BrowserClient;
class LineModel;
class NavigationActions;
class PlotsPanel;
class ProjectLayout;
class ProjectView;
class RefactorIntegration;
class StructurePanel;
class TestsPanel;
class CoveragePanel;
class WelcomePage;
class TodoPanel;
class IssueBrowser;
class ReviewPanel;
class RunPanel;
class SearchPanel;
class TerminalPanel;

/// 主視窗：專案樹、編輯器分頁、停駐面板與選單。
/// The main window: project tree, editor tabs, dockable tool panels and menus.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    /// 依命令列參數開啟：資料夾當專案、檔案在它所在的資料夾開；沒有參數時還原上次的工作階段。
    /// Open from the command line: a folder as the project, a file inside its folder; with no
    /// argument, restore the last session.
    void startWith(const QString& target);
    void start(const LaunchRequest& request);
    /// 另一次啟動交過來的要求：把視窗帶到前面，再照著做 / A request handed over by another launch: come to the front and do it.
    void answer(const LaunchRequest& request);
    /// 編輯器右鍵選單：照 PyCharm 加入程式碼動作、Go To、Refactor、執行與 Git，重用主選單的動作
    /// （MainWindowContextMenu.cpp）。
    /// The editor context menu: PyCharm's code actions, Go To, Refactor, Run and Git, reusing the main menu's
    /// actions (MainWindowContextMenu.cpp).
    void extendEditorContextMenu(QMenu* menu, CodeEditor* editor);

    void openProject(const QString& root, std::function<void()> opened = {});
    /// 依設定（或詢問）在這個視窗或新視窗開專案，像 PyCharm 開最近的專案。
    /// Open a project in this window or a new one, by the setting or by asking, as PyCharm does.
    void requestOpenProject(const QString& root);
    /// 在同一個行程的新視窗開啟 / Opens it in a new window of the same process.
    MainWindow* openProjectWindow(const QString& root);
    /// 這個行程裡開著這個資料夾的視窗 / The window of this process that has the folder open.
    static MainWindow* findProjectWindow(const QString& root);
    /// 帶到前面，沒有就開一個 / Brings it forward, or opens one.
    MainWindow* projectWindow(const QString& root);
    /// 開啟這個資料夾的審查；已經開著它的視窗優先 / Opens the review of this folder, in the window that has it open if there is one.
    void reviewProject(const QString& folder);
    CodeEditor* openFile(const QString& path);
    /// AI 代理的工具：讀取直接回答，edit_file 與 create_file 先請使用者核准 / Run an AI agent tool: reads answer at
    /// once, edit_file and create_file ask the user to approve first.
    void runAgentTool(const QString& name, const QJsonObject& input, std::function<void(const QString&, bool)> done);
    /// 說明 › 執行效能腳本 / Help › Run Performance Script.
    void runPerformanceScript();
    /// 不問任何問題地執行腳本、把 JSON 報告寫到 report 後結束程式（CI 的記憶體檢查）。結束代碼：0 成功，1 腳本或報告有問題。
    /// Run a script without asking anything, write a JSON report and exit (CI's memory check). The exit code is 0 on
    /// success and 1 when the script or the report fails.
    void runPerformanceScriptAndExit(const QString& script, const QString& report);
    void openLocation(const QString& path, const LspPosition& position);
    /// 打開審查視窗 / Open the review window.
    void showReview();

protected:
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void createDocks();
    void createGitDock();
    // 終端機或 AI 代理改檔後的反應（MainWindowExternalChanges.cpp）
    // Following files that a terminal or an AI agent changes (MainWindowExternalChanges.cpp).
    void createExternalChanges();
    // 建議排除 Git 忽略的大資料夾（MainWindowExclusions.cpp）/ Advice to exclude large folders that Git ignores (MainWindowExclusions.cpp).
    void createExclusionAdvice();
    void adviseExclusions();
    void offerExclusions(const QList<CrowdedFolder>& folders);
    // 審查視窗（MainWindowReview.cpp）/ The review window (MainWindowReview.cpp).
    void addReviewActions(QMenu* git);
    ReviewPanel* reviewPanel();
    void focusReview(ReviewPanel* panel);
    void showRequested(const LaunchRequest& request);
    /// 檔案在哪個倉庫路徑對應的磁碟位置 / Where a path of the repository is on disk.
    QString reviewedPath(const QString& path) const;
    /// 審查提示的來源：語言伺服器與覆蓋率 / Where the review hints come from: the language servers and coverage.
    void findReviewProblems(const QString& path, const QString& text, const std::function<void(const QList<Diagnostic>&, bool)>& ready);
    QList<CoverageMark> reviewCoverage(const QString& path, bool* outdated) const;
    void createMenus();
    /// 把長選單的相關項目收進子選單（MainWindowMenuLayout.cpp）/ Gathers related items of long menus into submenus.
    void organizeMenus();
    void createFileMenu();
    void createEditMenu();
    // 結構化搜尋與取代（MainWindowStructuralSearch.cpp）/ Structural search and replace (MainWindowStructuralSearch.cpp).
    void addStructuralSearchActions(QMenu* edit);
    void createNavigateMenu();
    void createCodeMenus();
    void createRunMenu();
    void createViewMenu();
    void createHelpMenu();
    void createStatusBar();
    QAction* addAction(QMenu* menu, const QString& text, const QKeySequence& shortcut, const std::function<void()>& slot);
    /// 對目前分頁的編輯器或它的 LSP 呼叫一個方法 / Call a method on the current tab's editor or its LSP link.
    std::function<void()> onEditor(void (CodeEditor::*method)());
    std::function<void()> onLsp(void (EditorLsp::*method)());
    void showToolPanel(QWidget* panel);
    /// 把停駐窗登記到圖示列，並疊到各自的位置 / Register the docks with the stripes and stack each in its place.
    void registerToolDocks();
    void hideToolPanel();
    QWidget* activeToolTab() const;
    void toggleToolTab();
    void liftToolTab(QWidget* panel);
    void dockToolTab(QWidget* panel, bool reveal);
    void restoreDefaultLayout();
    void showQuickToolActions();
    void toggleTerminal();
    void openPythonConsole();

    CodeEditor* currentEditor() const;
    EditorLsp* currentLsp() const;
    CodeEditor* editorForPath(const QString& path) const;
    QList<CodeEditor*> editors() const;
    void onCurrentTabChanged();
    void attachFileTools(CodeEditor* editor);
    /// 圖片、媒體與筆記本不當文字開；處理了就回傳 true / Images, media and notebooks never open as text; true when handled.
    bool openNonTextFile(const QFileInfo& info);
    /// 新開的編輯器分頁的訊號接線 / The signal wiring of a newly opened editor tab.
    void wireEditor(CodeEditor* editor);
    void updateTabTitle(CodeEditor* editor);
    void updateWindowTitle();

    bool saveEditor(CodeEditor* editor);
    bool saveAll(std::function<void()> resume = {});
    bool saveEditors(const QList<CodeEditor*>& targets, std::function<void()> resume);
    bool awaitSaves(const QList<CodeEditor*>& targets, std::function<void()> resume);
    bool confirmClose(const QList<CodeEditor*>& editors, const std::function<void()>& resume);
    void requestCloseTabs(const QList<CodeEditor*>& targets);
    void closeTab(int index);
    void newFile();
    void openFileDialog();
    void openFolderDialog();

    void goToFile();
    void goToLine();
    void fileStructure();
    void recentFiles();
    void findAction();
    void runCurrentFile();
    void showUsages(const QString& title, const QList<LspLocation>& locations);
    void applyWorkspaceEdit(const WorkspaceEdits& edits);
    void applyServerWorkspaceEdit(const WorkspaceEdits& edits, WorkspaceEditReply reply);
    ReplaceJob* startWorkspaceEdit(const WorkspaceEdits& edits, WorkspaceEditReply reply);
    /// 使用者自己改的，審查時不必再看 / The user's own changes, which a review need not show again.
    void recordOwnChanges(const QString& path, const QList<SavedText>& saves);
    void appendLog(const QString& text);
    void updateMemoryLabel();

    void restoreLayout();
    void restoreSession();
    void saveSession();

    // 專案與視窗（MainWindowProject.cpp）/ Projects and windows (MainWindowProject.cpp).
    void saveProjectSession();
    void restoreProjectSession();
    void populateRecentProjects(QMenu* menu);
    void recentProjectsPopup();
    void setProjectLayout(const ProjectLayout& project);
    void refreshAfterMove(const QString& from, const QString& to);
    void onPathRenamed(const QString& oldPath, const QString& newPath);
    void onPathDeleted(const QString& path);
    void applyKeymap();

    // 瀏覽與編輯輔助（MainWindowNavigation.cpp）/ Navigation and editing aids (MainWindowNavigation.cpp).
    NavigationPoint currentPlace() const;
    void recordCurrentPlace();
    void navigateBack();
    void navigateForward();
    void goToPlace(const NavigationPoint& point);
    void copyPathPopup(const QString& path);
    void copyToClipboard(const QString& text);
    void copyReference(const QString& path);
    void pasteFromHistory();
    void toggleAllToolWindows();
    void openInBrowser();
    void reloadAllFromDisk();
    void checkFilesChangedOnDisk();
    void onFileChangedOnDisk(const QString& path);
    void showTabMenu(const QPoint& position);
    void closeTabs(const QList<CodeEditor*>& editors);
    void enforceTabLimit();
    void runFile(const QString& path);

    // 釘選分頁、重新開啟關閉的分頁與和剪貼簿比較（MainWindowTabs.cpp）
    // Pinned tabs, reopening closed tabs and comparing with the clipboard (MainWindowTabs.cpp).
    void addEditorTabActions(QMenu* view);
    void addTabCloseActions(QMenu& menu, CodeEditor* editor);
    void addTabPinActions(QMenu& menu, CodeEditor* editor);
    static bool isPinned(const CodeEditor* editor);
    static QList<CodeEditor*> unpinnedEditors(const QList<CodeEditor*>& list);
    void setPinned(CodeEditor* editor, bool pinned);
    void refreshPinIcons();
    QStringList pinnedTabPaths() const;
    void rememberClosedTab(CodeEditor* editor);
    void reopenClosedTab();
    void compareWithClipboard(CodeEditor* editor);
    ClosedTabStack closedTabs_;

    // 執行設定（MainWindowRun.cpp）/ Run configurations (MainWindowRun.cpp).
    void addRunControls(QToolBar* toolbar);
    void createRunToolbar();
    void addHeaderButtons(QToolBar* toolbar);
    void createPlots();
    void refreshRunSelector();
    void loadRunConfigs();
    void saveRunConfigs();
    std::optional<RunConfig> selectedRunConfig() const;
    /// 遠端專案的設定在它的主機上執行；效能分析只在這台電腦上跑 / A remote project's configurations run on its host;
    /// profiling runs on this computer only.
    enum class RunPlace { Project, ThisComputer };
    /// 有 failed 時（AI 用戶端開始的）把原因交給它，也不跳出對話框 / With failed, for what an AI client starts, it receives the
    /// reason and no dialog opens.
    void prepareCommand(const RunConfig& config, std::function<void(RunCommand)> ready, RunPlace place = RunPlace::Project,
                        const std::function<void(const QString&)>& failed = {});
    void prepareTarget(const RunConfig& target, const std::optional<RemoteHost>& host, bool mayAsk, std::function<void(RunCommand)> done);
    DebugLaunch debugLaunch(const RunConfig& config, const RunCommand& command) const;
    void checkCoverage(const RunConfig& config, const RunCommand& command, quint64 request);
    void runSelected();
    void debugSelected();
    void runConfig(const RunConfig& config);
    void debugConfig(const RunConfig& config);
    void editRunConfigs();
    void runPopup();
    void showSettings(const QString& page = {});
    // 網頁框架的執行設定：偵測、建議與 manage.py 工作（MainWindowRunFrameworks.cpp）
    // Web framework run configurations: detection, suggestions and manage.py tasks (MainWindowRunFrameworks.cpp).
    void addFrameworkActions(QMenu* tools);
    void detectRunFrameworks(std::function<void()> done = {});
    void addSuggestedRunConfig(int index);
    void runManageTask();
    std::optional<RunConfig> djangoRunConfig() const;
    QList<RunConfig> detectedRunConfigs_;
    QAction* manageTaskAction_ = nullptr;
    // Run Anything，連按兩下 Ctrl（MainWindowRunAnything.cpp）/ Run Anything, double Ctrl (MainWindowRunAnything.cpp).
    void addRunAnythingActions(QMenu* runMenu);
    void runAnything();
    QString runAnythingFolder() const;
    void executeRunAnything(const QString& text, bool configuration, bool debug);
    void launchExternalCommand(const QString& text);

    // 外掛指令、排版程式、範本與 EditorConfig（MainWindowPlugins.cpp）
    // Plugin commands, formatters, templates and EditorConfig (MainWindowPlugins.cpp).
    void createPluginCommands();
    void onPluginsChanged(bool languagesChanged);
    void reformatCode();
    /// 明確存檔（Ctrl+S、Save All）：設定開啟時先用內建排版程式排版，結束（任何結果）或等太久後再存。
    /// An explicit save (Ctrl+S, Save All): with the setting on, reformat with the built-in formatter first and
    /// save once it ends, whatever the outcome, or after a time limit.
    void saveWithActions(CodeEditor* editor);
    void saveAllWithActions();
    /// 開始存檔前的排版；外掛排版程式或沒有排版程式時不開始並回傳 false。
    /// Start the formatting before a save; false, with nothing started, for plugin formatters or no formatter.
    bool startFormattingForSave(CodeEditor* editor, EditorLsp* lsp);
    void applyEditorConfig(CodeEditor* editor);
    PluginCommandManager* pluginCommands_ = nullptr;
    // 找不到 Python 時：下載安裝或選直譯器（MainWindowPython.cpp）
    // When there is no Python: download one or choose an interpreter (MainWindowPython.cpp).
    /// 不會等待：搜尋還沒結束時，結束（或逾時）後才問 / Never waits: while the search runs, it asks once it ends
    /// or times out.
    void offerPythonSetup(const QString& title);
    void askPythonSetup(const QString& title);
    /// 讓語言伺服器用專案的直譯器找套件 / Let the language server find packages in the project's interpreter.
    void shareInterpreterWithServers();
    void downloadPython();
    void createProjectVenv(const QString& baseInterpreter);
    void runVenvCommand(const QStringList& command);
    /// 正在等 Python 搜尋或正在問使用者：第二次要求不再疊上去 / Waiting for the Python search or asking the user:
    /// a second request is not stacked on top.
    bool pythonSetupPending_ = false;

    // PyCharm 預設鍵盤配置裡剩下的小動作（MainWindowExtras.cpp）
    // The last small actions of PyCharm's default keymap (MainWindowExtras.cpp).
    void addPyCharmExtras();
    void addExtraWindowActions();
    void stepBottomResult(int direction);
    void switchProjectWindow(int direction);
    void quickEvaluate();
    void goToCustomRegion();
    void applySettings();
    static void watchClipboard();

    QString projectRoot_;
    QTabWidget* tabs_ = nullptr;
    FindBar* findBar_ = nullptr;
    ProjectView* projectTree_ = nullptr;
    ToolWindows* toolWindows_ = nullptr;
    QAction* settingsAction_ = nullptr;
    QComboBox* runSelector_ = nullptr;
    PlotsPanel* plots_ = nullptr;
    QList<RunConfig> runConfigs_;
    QString selectedRun_;
    QFileSystemWatcher* fileWatcher_ = nullptr;
    /// 正在問「磁碟上的版本要不要載入」的檔案 / Files whose "load the version on disk?" question is open.
    QSet<QString> diskPrompts_;
    NavigationHistory history_;
    QPointer<CodeEditor> lastEditor_;
    NavigationPoint lastPlace_;
    bool navigating_ = false;
    QList<QDockWidget*> hiddenDocks_;
    QHash<CodeEditor*, quint64> tabActivation_;
    quint64 activationCounter_ = 0;
    ToolDock* projectDock_ = nullptr;
    LspManager* lsp_ = nullptr;
    FileIndex* fileIndex_ = nullptr;
    /// 問過要不要排除大資料夾的專案 / The project whose large folders have been asked about.
    QString advisedProject_;
    CheckpointQueue* checkpoints_ = nullptr;
    ReviewCommentStore* comments_ = nullptr;
    std::function<void()> afterCommentSave_;
    ReviewPanel* review_ = nullptr;
    ProjectInstance* instance_ = nullptr;
    DeploymentQueue* deployment_ = nullptr;
    DevContainerSession* devContainer_ = nullptr;
    McpBridge* mcp_ = nullptr;
    CodeQueries* queries_ = nullptr;
    QAction* mcpHttpAction_ = nullptr;
    QActionGroup* mcpAccessActions_ = nullptr;
    QToolButton* mcpStatus_ = nullptr;
    AgentMonitor* agents_ = nullptr;
    AgentHandoffDialog* handoff_ = nullptr;
    AgentWatch* agentWatch_ = nullptr;
    AgentLimitWatch* agentLimits_ = nullptr;
    AgentLimitStrip* agentLimitStrip_ = nullptr;
    QToolButton* agentStatus_ = nullptr;
    /// 上次走到的代理（turn()）/ The agent that was gone to last, as its turn().
    QString lastAgent_;
    /// 上次列出的工作樹 / The worktrees as listed last.
    QList<GitWorktree> worktrees_;
    QPointer<ShareSession> share_;
    MediaPlayerClient* media_ = nullptr;
    BrowserClient* browser_ = nullptr;
    /// 「當文字編輯」時略過圖片檢視 / Skips the image viewer for Edit as Text.
    bool openingAsText_ = false;
    /// 本機整行補全的模型；第一次使用時才學 / The local line completion model, learned on first use.
    std::shared_ptr<const LineModel> lineModel_;
    QString lineModelRoot_;
    QElapsedTimer lineModelAge_;
    bool lineModelTraining_ = false;
    /// 第一次用到時才建立 / Created on first use.
    IssueBrowser* issues_ = nullptr;
    /// 目前的工作（情境）與它這段前景時間的計時 / The active task (context) and the clock of its current foreground time.
    QString activeContext_;
    QElapsedTimer contextClock_;
    ProblemsPanel* problems_ = nullptr;
    RunPanel* run_ = nullptr;
    SearchPanel* search_ = nullptr;
    UsagePanel* usages_ = nullptr;
    QSet<ReplaceJob*> workspaceJobs_;
    GitIntegration* git_ = nullptr;
    TerminalPanel* terminal_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QLabel* positionLabel_ = nullptr;
    QLabel* serverLabel_ = nullptr;
    QLabel* problemsLabel_ = nullptr;
    QLabel* memoryLabel_ = nullptr;
    QStringList recentFiles_;

    // 除錯（MainWindowDebug.cpp）/ Debugging (MainWindowDebug.cpp).
    void createDebugPanel();
    void createDebugActions(QMenu* runMenu);
    void addJavaScriptDebugActions(QMenu* runMenu);
    QString projectInterpreter() const;
    void debugCurrentFile();
    /// byClient：AI 用戶端開始的，不把偵錯視窗帶到前面 / byClient: started by an AI client, so the Debug window stays where it is.
    void startDebugging(DebugLaunch launch, bool byClient = false);
    /// 使用者親手操作時，先從 AI 用戶端拿回控制權 / The session for something the user does by hand, taken back from an AI client first.
    DebugSession* debugByHand();
    void updateDebugControl();
    void onDebugFinished(bool failedToStart);
    void showExecutionLine(const QString& path, int line);
    void updateDebugState();
    void loadBreakpoints();
    void saveBreakpoints();
    BreakpointStore* breakpoints_ = nullptr;
    DebugSession* debugSession_ = nullptr;
    SharedDebug* sharedDebug_ = nullptr;
    QToolButton* takeOverButton_ = nullptr;
    bool clientDebugs_ = false;
    DebugPanel* debugPanel_ = nullptr;
    DebugLaunch lastDebugLaunch_;
    QList<QAction*> pausedActions_;
    QAction* pauseAction_ = nullptr;
    QAction* stopDebugAction_ = nullptr;
    QString executionPath_;
    int executionLine_ = -1;

    // 程式碼智慧：快速修正、參數提示、摺疊、多重游標、Structure 與 TODO（MainWindowCode.cpp）
    // Code intelligence: quick fixes, parameter info, folding, multiple carets, Structure and TODO
    // (MainWindowCode.cpp).
    void createCodeIntelligence();
    void addCodeIntelligenceActions(QMenu* code);
    void addCaretActions(QMenu* edit);
    void addCodeToolWindowActions(QMenu* view);
    // Python Packages 工具視窗與 Show Python Bytecode（MainWindowPackages.cpp）
    // The Python Packages tool window and Show Python Bytecode (MainWindowPackages.cpp).
    void addPythonPackageActions(QMenu* view, QMenu* tools);
    void showPythonPackages();
    void showPythonBytecode();
    // HTTP Client：.http 檔的執行、環境橫幅與回應紀錄（MainWindowHttpClient.cpp）
    // The HTTP Client: running .http files, the environment banner and the response history (MainWindowHttpClient.cpp).
    void addHttpClientActions(QMenu* tools);
    void attachEditorIntelligence(CodeEditor* editor, EditorLsp* lsp);
    StructurePanel* structure_ = nullptr;

    // 測試執行器、行號區選單與除錯進階選項（MainWindowTests.cpp）
    // The test runner, the gutter menu and the debugger extras (MainWindowTests.cpp).
    void createTestsPanel();
    void runTests(const QString& path);
    /// 從測試視窗偵錯一個測試，停在它失敗的那一行 / Debug one test from the Tests window and stop where it fails.
    void debugTest(const RunCommand& command);
    /// 記下測試結果，工作樹總覽與別的視窗才看得到 / Records the result for the worktree overview and other windows.
    void recordTests(int session);

    // AI 代理的狀態（MainWindowAgents.cpp）/ The AI agents' state (MainWindowAgents.cpp).
    void createAgentMonitor();
    void updateAgentStatus();
    void showAgents();
    /// 做完的看修改，其餘到它的終端機 / The changes of one that is done, otherwise its terminal.
    void showAgent(const AgentSession& agent);
    /// 把這個代理的終端機帶到前面；不在這個視窗時回傳 false / Bring its terminal forward; false when it is not in this window.
    bool showAgentTerminal(const QString& name);
    void showTurnReview(const AgentSession& agent);
    /// 在它的專案裡審查它改了什麼 / Reviews what it changed, in its own project.
    void reviewAgent(const AgentSession& agent);
    // 依序走過需要人的代理（MainWindowAgentQueue.cpp）/ Going through the agents that need somebody (MainWindowAgentQueue.cpp).
    void goToNextAgent();
    void goToAgent(const AgentSession& agent, const QString& turn = {});
    /// 這個行程裡哪個視窗有這個終端機，就到那裡 / Goes to whichever window of this process has the terminal.
    static bool arriveAtAgent(const QString& terminal, const QString& turn);
    void bringToFront();
    /// 「隨處搜尋」裡的代理與工作樹；data 是選了要做的事 / The agents and worktrees in Search Everywhere. Their data is what choosing them does.
    QList<QuickItem> placesToGo();
    void findPlacesToGo(QObject* context, const std::function<void()>& found);
    void announceAgent(const AgentSession& agent);
    /// 視窗關閉時，它的終端機與裡面的代理也結束 / The window's terminals end with it, and so do the agents in them.
    void forgetOwnAgents();
    void addAgentHookActions(QMenu* menu);
    /// 代理工具視窗：操控代理與看用量 / The Agents tool window, to control agents and see what they used.
    void showAgentPanel();
    AgentHandoffDialog* handoffDialog();
    /// 第一次開專案時打開代理視窗，除非上次離開時是關著的 / Opens the Agents window with the first project, unless it was closed when the editor ended.
    void openAgentPanelAtStart();
    void rememberAgentPanel() const;
    void connectAgentPanel(AgentPanel* panel);
    /// prompt 是先填好的要做的事 / prompt fills in the task beforehand.
    void startAgentHere(const QString& prompt = {});
    /// 把 Claude Code 的狀態列設定複製起來，額度才會送到編輯器 / Copy the status line for Claude Code that sends its limits to the editor.
    void connectClaudeLimits();
    void writeClaudeSettings(const QString& path, const QString& helper);
    /// 先跑準備指令，再啟動代理 / Runs the setup, then starts the agent.
    void startAgent(const AgentRequest& request);
    void runAgentSetup(const AgentRequest& request, qsizetype step);
    void launchAgent(const AgentRequest& request);
    /// 在這個視窗的終端機接續以前的對話 / Goes on with an earlier conversation in this window's terminals.
    void resumeConversation(const PastConversation& conversation);
    /// 關閉專案時還在執行的代理，下次打開時問要不要接回 / The agents that still run when the project closes, offered again when it opens.
    void saveInterruptedAgents(QSettings& settings) const;
    void offerInterruptedAgents();
    /// 結束做完的代理，記得它的對話；它啟動的程式還在執行就不結束 / Ends an agent that is done and remembers its conversation, unless programs that it
    /// started still run.
    void restAgent(const ListedAgent& agent);
    void saveRestingAgents() const;
    /// 找到這些對話，再在這裡交給 found / Finds these conversations and passes them to found, here.
    void findConversations(const QJsonArray& wanted, std::function<void(const QList<PastConversation>&)> found);
    void updateTerminalContext();
    /// 啟用這個資料夾自己的虛擬環境 / With the folder's own virtual environment activated.
    static QProcessEnvironment environmentFor(const QString& folder);
    /// 放進代理的輸入欄，由使用者按 Enter；有好幾個代理時先問要給誰
    /// Puts text in an agent's input for the user to submit, and asks which agent when there are several.
    void sendToAgent(const QString& text);
    /// 沒有代理時，用這段文字啟動一個 / With no agent running, start one with this text.
    void startAgentWith(const QString& text);
    void offerToAgent(const QString& text, TerminalWidget* terminal, const AgentSession* agent);
    void sendDebugStateToAgent();
    /// 代理用 MCP 寫下的一行進度 / The line about its progress that an agent wrote through MCP.
    void recordAgentProgress(const QJsonObject& arguments, std::function<void(const QJsonObject&)> reply);
    /// target 是檔案、資料夾或節點 id / target is a file, a folder or a node id.
    static RunConfig testConfig(const QString& target);
    void runPytest(const QString& title, const RunCommand& command);
    void addTestActions(QMenu* runMenu);
    void addDebugExtras(QMenu* runMenu);
    void attachDebugger();
    void showGutterMenu(CodeEditor* editor, int line, const QPoint& globalPos);
    TestsPanel* tests_ = nullptr;
    ToolDock* structureDock_ = nullptr;
    TodoPanel* todo_ = nullptr;

    // 編輯工具：編碼、書籤、文字轉換、即時範本、巨集等（MainWindowEdit.cpp）
    // Editing tools: encodings, bookmarks, text transforms, live templates, macros and more
    // (MainWindowEdit.cpp).
    void createEditingTools();
    EditingTools* editing_ = nullptr;

    // PyCharm 的工具：Git Log、VCS 彈出選單、執行與除錯補充、Python Console、版面、縮放、本機歷史、草稿檔
    // （MainWindowTools.cpp）/ PyCharm's tools: Git Log, the VCS popup, run and debug extras, the Python
    // Console, layout, zoom, Local History and scratch files (MainWindowTools.cpp).
    void createTools();
    void addToolActions();
    void addAssistantActions(QMenu* tools);
    void addRunToolActions(QMenu* runMenu);
    void addPerformanceActions(QMenu* runMenu, QMenu* tools);
    void measurePython(const RunConfig& config, int iterations);
    void addLayoutActions(QMenu* view);
    void jumpToLastToolWindow();
    QDockWidget* lastToolWindow() const;
    void toggleMaximizeToolWindow(QDockWidget* dock = nullptr);
    void executeInPythonConsole();
    void showRemoteHosts();
    void showDiagram();
    void showLearn();
    void showAssistant();
    void addContextActions(QMenu* tools);
    void saveContext();
    void chooseContext(bool remove);
    void applyContext(const WorkContext& context);
    void activateContext(const QString& name);
    void flushContextTime();
    IssueBrowser* issues();
    void openTask();
    void switchToTask(const QString& name);
    void startOnIssue();
    void chooseIssue(const QString& title, const QList<IssueTask>& tasks, std::function<void(const IssueTask&)> then);
    void addDeploymentActions(QMenu* tools);
    void withDeploymentHost(std::function<void(const RemoteHost&)> next, bool choose = false);
    void planDeployment(const RemoteHost& host, const QStringList& files, bool onlyChanged, bool confirm);
    void deployChangedFiles();
    void deployCurrentFile();
    void uploadOnSave(const QString& path);
    void startUpload(const RemoteHost& host, const DeploymentPlan& plan);
    void uploadForRemoteRun(const RemoteHost& host, std::function<void(bool)> then);
    void saveAndUpload(const RemoteHost& host, const std::function<void(bool)>& then);
    void uploadThen(const RemoteHost& host, const DeploymentPlan& plan, const std::function<void(bool)>& then);
    void addMcpActions(QMenu* tools);
    void addMcpAccessActions(QMenu* menu);
    McpBridge* mcpBridge();
    McpAccess mcpAccess() const;
    void setMcpAccess(McpAccess access);
    void updateMcpStatus();
    void serveMcpOverHttp(bool enabled);
    void addShareActions(QMenu* tools);
    void addRemoteDevelopmentActions(QMenu* tools);
    // Dev Container（MainWindowDevContainer.cpp）/ Dev Containers.
    void addDevContainerActions(QMenu* tools);
    void onDevContainerChanged();
    void offerContainerLanguageServer();
    void openContainerTerminal();
    /// 專案有 devcontainer.json 時在狀態列提示 / Hint in the status bar when the project has a devcontainer.json.
    void announceDevContainer();
    std::optional<RemoteHost> askRemoteProject();
    void openRemoteProject();
    std::optional<RemoteHost> remoteProjectHost() const;
    void synchronizeMirror(const RemoteHost& host, std::function<void()> then);
    void reportMirrorOutcome(const MirrorOutcome& outcome);
    void openRemoteTerminal();
    void useRemoteLanguageServer();
    void completeLineLocally();
    void openImage(const QString& path);
    void openMedia(const QString& path);
    void openWebBrowser();
    void completeLineWithLocalModel();
    void configureLocalModel();
    void addSettingsSync(QMenu* manage, std::function<void()> reapply);
    void showPerformanceReport(const QString& report);
    PerfRunner* startPerformanceScript(const PerfScript& script);
    void trainLineModel(std::function<void()> then);
    bool approveAgentEdit(const QString& title, const QString& preview);
    void editForAgent(const QString& path, const QJsonObject& input, std::function<void(const QString&, bool)> done);
    void createForAgent(const QString& path, const QString& content, std::function<void(const QString&, bool)> done);
    void enableDeployment(const QString& root, const QString& hostName);
    std::optional<QString> askShareName();
    void shareCurrentFile();
    void joinShareSession();
    void openSharedSnapshot(QPointer<ShareSession> session, const QString& fileName, const QString& text);
    void watchShareSession(ShareSession* session);
    QString mcpProjectPath(const QString& input) const;
    void answerMcpTool(const QString& name, const QJsonObject& arguments, std::function<void(const QJsonObject&)> reply);
    void answerReviewComments(std::function<void(const QJsonObject&)> reply);
    void resolveReviewComment(const QJsonObject& arguments, std::function<void(const QJsonObject&)> reply);
    using McpReply = std::function<void(const QJsonObject&)>;
    CodeQueries* codeQueries();
    /// 不是程式碼工具時回傳 false / False when it is not one of the code tools.
    bool answerMcpCode(const QString& name, const QJsonObject& arguments, const McpReply& reply);
    bool answerMcpDebug(const QString& name, const QJsonObject& arguments, const McpReply& reply);
    void startMcpDebugging(const QJsonObject& arguments, const McpReply& reply);
    void controlMcpDebugging(const QJsonObject& arguments, const McpReply& reply);
    void evaluateForMcp(const QJsonObject& arguments, const McpReply& reply);
    void changeMcpBreakpoint(const QJsonObject& arguments, bool remove, const McpReply& reply);
    void replyDebugState(int frame, const McpReply& reply);
    bool answerMcpTests(const QString& name, const QJsonObject& arguments, const McpReply& reply);
    void startMcpTests(const QJsonObject& arguments, const McpReply& reply);
    /// 編輯器裡還沒存檔的檔案；AI 用戶端開始的執行不替使用者存檔，只提醒 / Files not saved in the editor. A run an AI client starts
    /// does not save them for the user; it only says so.
    QString unsavedNote() const;
    void answerProblems(const QStringList& paths, const QString& note, const McpReply& reply);
    void answerChangedProblems(bool sinceReview, const McpReply& reply);
    void answerPlaces(const QString& path, const QJsonObject& arguments, bool references, const McpReply& reply);
    void answerSymbols(const QString& path, const McpReply& reply);
    void answerRename(const QString& path, const QJsonObject& arguments, bool apply, const McpReply& reply);
    void applyMcpRename(const WorkspaceEdits& edits, const McpReply& reply);
    void answerMcpQuery(const QString& name, const QJsonObject& arguments, std::function<void(const QJsonObject&)> reply);
    void toggleTemporaryBreakpoint();
    void smartStepInto();
    void viewBreakpoints();
    void attachToProcess();
    void attachToAddress(const QString& address);
    void stopBackgroundProcesses();
    void debugPopup();
    void showLocalHistory(const QString& path);
    // Local History：開在某個版本（UTC 毫秒，0 為最新），以及整個專案的 Recent Changes
    // Local History opened at a revision (UTC milliseconds, 0 for the newest) and the project's Recent Changes.
    void showLocalHistoryAt(const QString& path, qint64 revisionMs);
    void showRecentChanges();
    void newScratchFile();
    void listScratchFiles();
    void contextHelp();
    void exportToTextFile();
    GitLogPanel* gitLog_ = nullptr;
    // GitHub 的 Pull Requests 工具視窗，第一次使用才建立（MainWindowPullRequests.cpp）
    // The GitHub Pull Requests tool window, created on first use (MainWindowPullRequests.cpp).
    void addPullRequestActions(QMenu* gitMenu, QMenu* view);
    void showPullRequests(bool create);
    // PyCharm 的 Notifications：通知中心、泡泡、工具視窗與狀態列的鈴鐺；通知中心用 NotificationCenter::of(this) 找
    // （MainWindowNotifications.cpp）/ PyCharm's Notifications: the centre, balloons, the tool window and the status
    // bar bell; the centre is found with NotificationCenter::of(this) (MainWindowNotifications.cpp).
    void createNotifications();
    /// 未存檔內容的備份與更新檢查（MainWindowNotifications.cpp）/ Backups of unsaved text and the update check.
    void createRecovery();
    void addNotificationActions(QMenu* view);
    void addNotificationBell();
    void toggleNotifications();
    std::unique_ptr<LocalHistory> localHistory_;
    QPointer<TerminalWidget> pythonConsole_;
    QPointer<QDockWidget> lastToolDock_;
    QByteArray defaultLayout_;
    QByteArray layoutBeforeMaximize_;
    // 重構與程式碼整理（MainWindowRefactor.cpp）/ Refactoring and code clean-up (MainWindowRefactor.cpp).
    void createRefactoring();
    RefactorIntegration* refactor_ = nullptr;
    // Python 意圖動作（MainWindowIntentions.cpp）/ Python intentions (MainWindowIntentions.cpp).
    void createIntentionActions(QMenu* code);
    void showIntentionActions();
    void showSurroundWith();
    void showUnwrap();
    void completeStatement();
    void attachPythonAssists(CodeEditor* editor);
    // PyCharm 其餘的導覽與編輯動作（MainWindowNavigate.cpp）/ The rest of PyCharm's navigation and editor
    // actions (MainWindowNavigate.cpp).
    void createNavigationActions();
    NavigationActions* navigation_ = nullptr;

    // 專案生命週期：歡迎畫面、新專案、關閉專案、覆蓋率（MainWindowProjectLifecycle.cpp）
    // The project lifecycle: welcome screen, new and closed projects, coverage (MainWindowProjectLifecycle.cpp).
    void createProjectLifecycle();
    void addProjectLifecycleActions(QMenu* file);
    void addCoverageActions(QMenu* runMenu);
    void addCoverageToolbarAction(QToolBar* toolbar, QAction* before);
    void showWelcome();
    void hideWelcome();
    QByteArray layoutToSave() const;
    bool shouldOpenLastProject(const QString& root) const;
    void closeProject();
    /// 還有執行中的程式時先問要不要停掉；false 表示使用者取消 / Ask before stopping programs that still run;
    /// false when the user cancels.
    bool confirmStopProjectProcesses();
    bool confirmLeaveProject(const std::function<void()>& resume, bool closingWindow = false);
    /// 收掉目前專案的工作階段、程式、分頁、終端機與瀏覽紀錄（開別的專案與關閉專案共用）
    /// Wind down the current project's session, programs, tabs, terminals and navigation history (shared by
    /// opening another project and closing this one).
    void leaveProject();
    void newProject();
    void attachCoverage(CodeEditor* editor);
    void runSelectedWithCoverage();
    void startCoverageRun(const RunConfig& config, const RunCommand& command);
    void installPythonPackage(const QString& python, const QString& package, const std::function<void()>& done);
    void startPackageInstall(const QStringList& command, const QString& package, const std::function<void()>& done);
    WelcomePage* welcome_ = nullptr;
    CoveragePanel* coveragePanel_ = nullptr;
    QByteArray welcomeState_;
    QHash<QString, quint64> coverageRequests_;
    quint64 nextCoverageRequest_ = 0;
    QHash<QString, QList<CoverageMark>> coverageMarks_;
    bool showCoverage_ = false;
    QString coverageKeyPath_;
    QString coverageKey_;

public:
    /// 在 coverage.py 底下執行一個設定，結果進 Coverage 視窗與編輯器行號區（執行行號區的按鈕也呼叫它）。
    /// Run a configuration under coverage.py, with results in the Coverage window and the editors'
    /// gutters; the run gutter's buttons call this too.
    void runWithCoverage(const RunConfig& config);
    // 編輯器的視覺輔助、分割編輯器與其餘檢視動作（MainWindowView.cpp）
    // Editor visual aids, split editors and the remaining view actions (MainWindowView.cpp).
    void createEditorViewFeatures();
    void setupSplitView(CodeEditor* view);
    void addEditorViewActions(QMenu* view);
    void addEditorViewNavigation(QMenu* view);
    void splitCurrent(Qt::Orientation orientation);
    void openInRightSplit(const QString& path);
    void moveToOppositeGroup();
    void openInNewWindow();
    void jumpToSource();
    void externalDocumentation();
    void newInThisDirectory();
    void createInDirectory(const QString& directory, const QString& suffix);
    void searchText();
    void saveSplitSession(QSettings& settings, const QString& group) const;
    void restoreSplitSession(const QSettings& settings, const QString& group);
    EditorDecorations* decorations_ = nullptr;
    RecoveryController* recovery_ = nullptr;
    UpdateChecker* updates_ = nullptr;
    EditorSplitGroups* split_ = nullptr;

private:
    // PyCharm 的 View › Appearance 模式：專注、簡報、禪與全螢幕；一次一種，不存進設定（MainWindowViewModes.cpp）
    // PyCharm's View › Appearance modes: Distraction Free, Presentation, Zen and Full Screen; one at a time, never
    // saved (MainWindowViewModes.cpp).
    enum class ViewMode { Normal, DistractionFree, Presentation, Zen, FullScreen };
    struct ViewModeSnapshot {
        QByteArray layout;
        QList<QPointer<QWidget>> hiddenBars;
        Qt::WindowStates windowState;
        int editorZoom = 0;
        int columnLimit = 0;
        bool centralFill = false;
    };
    void addViewModeActions(QMenu* view);
    void toggleViewMode(ViewMode mode);
    void enterViewMode(ViewMode mode);
    void leaveViewMode();
    void hideViewChrome();
    void hideEditorChrome();
    void centreEditorColumn();
    void syncViewModeActions();
    bool hidesChrome() const { return viewMode_ != ViewMode::Normal && viewMode_ != ViewMode::FullScreen; }
    ViewMode viewMode_ = ViewMode::Normal;
    bool agentPanelOffered_ = false;
    ViewModeSnapshot viewModeSnapshot_;
};

}  // namespace je
