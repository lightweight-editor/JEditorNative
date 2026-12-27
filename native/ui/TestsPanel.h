#pragma once

#include "core/PytestResults.h"
#include "core/HandoffPackage.h"
#include "core/Coverage.h"
#include "core/RunConfig.h"

#include <QDateTime>
#include <QHash>
#include <QMap>
#include <QPointer>
#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QCheckBox;
class QDialog;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QStackedWidget;
class QTabWidget;
class QTemporaryDir;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace je {

class CheckpointQueue;
class CoveragePanel;
class RunPanel;
struct HandoffDraft;
struct Review;
class RerunDialog;
class SharedDebug;
class SequenceRuns;
struct DebugExpectation;
struct ReplyReport {
    int session;
    QString title;
    QString outcome;
    QString tree;
};
class ConsoleOutput;
class ConsoleProcess;
bool sameLocalCommand(const RunCommand& a, const RunCommand& b);

/// 遠端專案的測試在執行前要先上傳改過的檔案；done(false) 表示沒有成功，不要執行。
/// Before the tests of a remote project run, changed files are uploaded; done(false) means that failed and nothing runs.
using BeforeRemoteRun = std::function<void(const RemoteHost& host, std::function<void(bool)> done)>;

/// 一次測試，給 AI 用戶端用編號查詢；使用者自己開始的也有編號。
/// One test run, which AI clients ask about by its number; runs the user starts have one too.
struct TestSession {
    enum class State { Preparing, Running, Finished };

    int id = 0;
    QString title;
    State state = State::Preparing;
    QString summary;
    QList<TestCaseResult> cases;
    /// 沒有結果可列時，輸出的最後幾行 / The last lines of the output when there are no results to list.
    QString output;
    QDateTime began;
    /// 跑到最後並有結果 / It ran to its end and has results.
    bool complete = false;
    /// 指定節點的結果不能取代原組態紀錄 / A targeted rerun must not replace the configuration's record.
    bool subset = false;
    bool currentProject = true;
};

/// 每個執行設定有獨立的程序、測試報告與檢視。
/// Each configuration has its own process, report and view.
class TestConsole final : public QWidget {
    Q_OBJECT

public:
    TestConsole(QWidget* parent, BeforeRemoteRun beforeRemote);
    ~TestConsole() override;

    /// session 是先前預告的編號；0 表示這時才編 / session is the number announced before; 0 numbers the run now.
    void run(const RunCommand& command, int session = 0);
    TestSession session() const;
    void stop();
    bool isRunning() const;
    void rerun();

signals:
    void locationActivated(const QString& path, int line, int column);
    /// 偵錯這個測試；command 已經只跑它 / Debug this test; command already runs only it.
    void debugRequested(const je::RunCommand& command);
    /// 把失敗的測試交給代理 / Hand failed tests to an agent.
    void sendRequested(const QString& text);
    void draftRequested(int session, const QList<je::TestCaseResult>& failures);
    void measureRequested(const QString& id);
    void orderRequested(int reportIndex);
    void runningChanged(bool running);
    /// 工作階段結束：通過與失敗（含錯誤）的數量，以及摘要（系統通知用）/ The session ended: the passed and
    /// failed (errors included) counts and the summary (for system notifications).
    void ended(int passed, int failed, const QString& summary);

private:
    friend class TestsPanel;
    friend class SequenceRuns;
    friend class RerunDialog;
    enum class Phase { Idle, Sampling, Preparing, Executing, LoadingReport, Displaying };

    QWidget* createToolbar();
    void start(QStringList targets = {}, int session = 0);
    void beginRun(bool subset, int session, Phase phase);
    void prepare(QStringList targets);
    void startAgain(const QStringList& targets);
    void launch(const TestInvocation& invocation);
    void rerunFailed();
    void runSelected();
    /// 選了一個測試時的結果；選了檔案、類別或好幾個就沒有 / The one selected test; nothing for a file, a class or several.
    const TestCaseResult* selectedTest() const;
    void debugSelected();
    /// 只送選取的，或全部失敗的 / Only the selected ones, or every failure.
    void sendFailures(bool selectedOnly);
    QList<TestCaseResult> chosenFailures(bool selectedOnly) const;
    void addToDraft();
    bool canDraft() const;
    void showMenu(const QPoint& position);
    void onFinished(int exitCode, bool crashed, const QString& launchError);
    void finish(const QString& text);
    void applyFilter();
    void showPage(int page);
    void populateBatch();
    void showDetails();
    void activate(QTreeWidgetItem* item);
    QStringList selectedNodeIds() const;
    QString absolutePath(const QString& path) const;

    QToolButton* runAllButton_;
    QToolButton* rerunFailedButton_;
    QToolButton* runSelectedButton_;
    QToolButton* debugButton_;
    QToolButton* sendButton_;
    QToolButton* draftButton_;
    QToolButton* stopButton_;
    QLineEdit* filter_;
    QCheckBox* showPassed_;
    QCheckBox* errorsOnly_;
    QLabel* summary_;
    QTreeWidget* tree_;
    QPlainTextEdit* details_;
    ConsoleOutput* output_;
    QStackedWidget* stack_;
    QToolButton* previous_;
    QToolButton* next_;
    QLabel* pageLabel_;
    QTimer* batch_;
    QTimer* filterTimer_;
    Phase phase_ = Phase::Idle;
    quint64 task_ = 0;
    int session_ = 0;
    int configuration_ = 0;
    bool subset_ = false;
    bool currentProject_ = true;
    int exitCode_ = -1;
    QString lastConfigurationRun_;
    /// 使用者或 AI 用戶端按了停止；程序可能以一般的結束碼結束 / Stop was asked for; the process may still end with an ordinary exit code.
    bool stopped_ = false;
    QDateTime began_;
    ConsoleProcess* process_ = nullptr;
    std::shared_ptr<QTemporaryDir> directory_;
    RunCommand command_;
    BeforeRemoteRun beforeRemote_;
    QList<TestCaseResult> results_;
    CaseSequence sequence_;
    QHash<QString, TestConditions> conditions_;
    TestRunSummary totals_;
    QStringList failed_;
    QString reportText_;
    std::shared_ptr<std::atomic_bool> cancel_;
    std::shared_ptr<std::atomic_bool> cancelFilter_;
    QList<int> visible_;
    QHash<QString, QTreeWidgetItem*> groups_;
    int page_ = 0;
    int inserted_ = 0;
};

/// 不同組態可以同時執行。相同組態正在執行時選中原來的分頁。
/// Distinct configurations run concurrently. Reopening a running one selects its existing tab.
class TestsPanel final : public QWidget {
    Q_OBJECT

public:
    explicit TestsPanel(QWidget* parent = nullptr);
    void setBeforeRemoteRun(BeforeRemoteRun beforeRemote);
    void run(const QString& title, const RunCommand& command, int session = 0);
    /// 指令還在準備（例如上傳到遠端）時先給編號，之後以同一個編號 run 或 abandon。
    /// Number a run whose command is still being prepared, an upload to a remote host for example. run or abandon follows with the
    /// same number.
    int announce(const QString& title);
    /// 還沒開始就結束，reason 會成為摘要 / End it before it started; reason becomes the summary.
    void abandon(int session, const QString& reason);
    /// 0 是最近一次；分頁關掉或同一個分頁又跑過之後就查不到了。
    /// 0 is the latest. A run is gone once its tab was closed or used for another run.
    std::optional<TestSession> session(int id) const;
    bool canHandoff(int session) const;
    SequenceRuns* sequences() const { return sequences_; }
    void setHandoff(int number, int session, const QStringList& ids);
    void inheritHandoff(int number, int source, const QStringList& ids);
    int sessionBoundary() const;
    bool canReassignHandoff(int source, const QStringList& ids) const;
    void restartHandoff(int number, const QStringList& ids);
    void reassignHandoff(int number, int source, const QStringList& ids);
    int localHandoff(int source, const QStringList& ids);
    void selectHandoff(int number);
    void forgetHandoff(int number);
    void resetHandoffProject();
    QString handoffSummary(int number) const;
    bool handoffVerified(int number, const QString& tree) const;
    bool handoffPassed(int number, const QString& nodeId, const QString& tree) const;
    QStringList handoffTargets(int number) const;
    QString projectNode(int number, const QString& id) const;
    std::optional<PackageObservation> handoffObservation(int number, const QString& id) const;
    bool reviewExternalTest(const QString& projectNode, const QString& source, const std::optional<PackageObservation>& observation);
    bool knowsExternalTest(const QString& projectNode) const;
    QList<ReplyReport> replyReports(const QString& projectNode) const;
    int rerunReply(int session, const QString& projectNode);
    bool noteReplyTest(int session, const QString& projectNode);
    void planReruns(const QList<int>& numbers, const QHash<int, QStringList>& reasons = {});
    bool setTestEnvironment(int number, const QString& id, int session, bool required);
    void setSharedDebug(SharedDebug* debug);
    bool importTest(const QString& projectNode, HandoffDraft& draft) const;
    QStringList handoffGaps(int number, const QString& tree, bool requireReproduction, bool requireCoverage,
                            const QString& target = {}) const;
    void setCaseCoverage(CoveragePanel* panel, RunPanel* runs, std::function<const Review*()> review,
                         std::function<QString(const QString&)> reviewPath = {});
    int handoffRevision(int number) const;
    void setIntegrationContext(std::function<QString()> root, std::function<QString()> branch, std::function<QString()> unsaved);
    QList<TestCaseResult> handoffFailures(int number) const;
    void setHandoffChecks(CheckpointQueue* queue, std::function<bool()> unsaved);
    void checkHandoff(int number, QObject* context, std::function<void()> ready);
    bool isRunning() const;
    QStringList runningTitles() const;
    void stopTitled(const QString& title);
    void stop();
    void rerun();

signals:
    void handoffChanged(int number);
    void debugLineRequested(const je::RunCommand& command, const QString& path, int line);
    void handoffTargetReplaced(int number, const QString& previous, const QString& replacement);
    void locationActivated(const QString& path, int line, int column);
    void debugRequested(const je::RunCommand& command);
    void sendRequested(const QString& text);
    void draftRequested(int session, const QList<je::TestCaseResult>& failures);
    void runningChanged(bool running);
    /// 某個分頁的測試結束了（系統通知用）/ A tab's test session ended (for system notifications).
    void sessionEnded(const QString& title, int passed, int failed, const QString& summary);
    /// 這個編號的測試結束了，包括沒能開始的 / The run with this number is over, including one that could not start.
    void sessionSettled(int session);

private:
    friend class RerunDialog;
    friend class SequenceRuns;
    SequenceRuns* sequences_;
    struct Environment {
        int group;
        QString title;
        QString node;
        bool required;
        int assignedAfter = 0;
    };
    struct Reproduction {
        QString location;
        QString description;
        TargetObservation original;
        TargetObservation candidate;
    };
    struct Handoff {
        bool imported = false;
        int plannerConfiguration = 0;
        bool groupRun = false;
        QHash<QString, QList<Environment>> environments;
        QString originalDirectory;
        QPointer<TestConsole> console;
        RunCommand command;
        QStringList ids;
        QStringList selected;
        QHash<QString, TargetEvidence> evidence;
        QHash<QString, Reproduction> comparisons;
        QHash<QString, QStringList> external;
        QHash<QString, CaseCoverage> measurements;
        QHash<QString, CaseCoverage> pending;
        bool runningOriginal = false;
        QMap<QString, QStringList> sources;
        QStringList unexpected;
        QStringList retired;
        int revision = 1;
        bool complete = false;
        QString baseline;
        int rerun = 0;
        QString result;
        QList<TestCaseResult> failures;
        QString before;
        QString after;
        QString latest;
        bool unsaved = false;
    };
    Handoff freshAssignment(const Handoff& original, const QStringList& ids) const;
    TestConsole* handoffSource(int session) const;
    void rerunHandoff();
    void runTargets(const QStringList& selected, bool original = false, int number = 0, bool groupRun = false);
    int planGroup(TestConsole* console, const QString& id);
    void previewDebug(QDialog* view, int group, const QString& id);
    void launchFailure(QDialog* view, int group, const QString& id, const QString& file, int line,
                       const DebugExpectation& expected, const TargetObservation& failure);
    bool runPassed(int number, const QString& id, const QString& tree) const;
    QStringList environmentGaps(int number, const QString& id, const QString& tree) const;
    bool environmentPassed(const Environment& entry, const QString& tree) const;
    QString coveredChange(const Handoff& group, const QString& id) const;
    QString reportNode(const TestConsole& console, const QString& projectId) const;
    QPointer<QDialog> plan_;
    QPointer<SharedDebug> sharedDebug_;
    void recordTargets(Handoff& handoff);
    void showCases();
    void fillCases();
    static QString describe(const TargetObservation& item);
    void addCaseTools(QDialog* view, QTreeWidget* tree);
    void showComparison(const QString& id);
    void fillComparison(QDialog* view, int number, const QString& id);
    bool hasCoverage(const Handoff& handoff, const QString& id, const QString& tree) const;
    const TestCaseResult* localTest(const QString& projectNode) const;
    void measureCase(int number, const QString& id);
    void showCaseLines(int number, const QString& id);
    void fillCaseLines(QDialog* view, int number, const QString& id, const QString& tree);
    QPointer<CoveragePanel> coverage_;
    QPointer<RunPanel> runs_;
    std::function<const Review*()> review_;
    std::function<QString(const QString&)> reviewPath_;
    int nextMeasurement_ = 0;
    void previewTests(const QStringList& ids);
    void importTests(TestConsole* console);
    void mergeTests(TestConsole* console, const QStringList& ids, const QString& source);
    void replaceTarget(const QString& id, const QString& candidate);
    void debugTarget(const QString& id);
    QString integrationRoot(const RunCommand& command) const;
    QString integrationLabel(const TestConsole& console) const;
    std::function<QString()> root_;
    std::function<QString()> branch_;
    std::function<QString()> unsavedNote_;
    QPointer<QDialog> caseDialog_;
    QPointer<QDialog> transfer_;
    int nextIntegration_ = 0;
    void finishHandoff(const TestConsole& console);
    void sample(QObject* context, std::function<void(const QString&)> ready);
    void updateSample(int number, int rerun, bool atEnd, const QString& tree);
    void refreshHandoff();
    QString targetResult(Handoff& handoff) const;
    QString sampleStatus(const Handoff& handoff) const;
    QMap<int, Handoff> handoffs_;
    int selectedHandoff_ = 0;
    QPointer<CheckpointQueue> checkpoints_;
    std::function<bool()> unsaved_;
    int projectBoundary_ = 0;
    QWidget* handoffBar_;
    QToolButton* rerunHandoffButton_;
    QLabel* handoffStatus_;
    TestConsole* addConsole(const QString& title);
    QTabWidget* tabs_;
    BeforeRemoteRun beforeRemote_;
    /// 還沒開始或沒能開始的 / Runs that have not started, or could not.
    QMap<int, TestSession> announced_;
};

}  // namespace je
