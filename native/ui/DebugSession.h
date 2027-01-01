#pragma once

#include "core/PytestDebug.h"
#include "core/RemoteHost.h"
#include "core/RunConfig.h"

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

class QTimer;

namespace je {

class BreakpointStore;
class DapClient;
struct DebugTarget;

/// 要除錯的程式：腳本或模組（二選一）、參數、工作目錄與環境變數。
/// What to debug: a script or a module (one of them), arguments, working directory and environment.
struct DebugLaunch {
    enum class Adapter { Python, Node, Chrome };

    QString python;
    QString program;
    QString module;
    QStringList arguments;
    QString workingDirectory;
    /// 空的表示沿用系統環境 / Empty means the system environment.
    QProcessEnvironment environment;
    /// 連到已經以 `debugpy --listen` 執行的程式（埠號大於 0 時）；python 只用來啟動轉接器。
    /// Attach to a program already running under `debugpy --listen` (when the port is above 0); python
    /// only starts the adapter then.
    QString attachHost;
    int attachPort = 0;
    Adapter adapter = Adapter::Python;
    QString endpoint;
    /// 在這台 SSH 或 Docker 主機上執行 program 的遠端副本並除錯（本機不需要 debugpy）。
    /// Run and debug the remote copy of program on this SSH or Docker host (no local debugpy needed).
    std::optional<RemoteHost> remote;
    /// 遠端除錯一個執行設定時的完整指令（本機鏡像的路徑）；沒有時只除錯 program 這個檔案。
    /// The whole command of a run configuration debugged remotely, with the local mirror's paths; without it only the
    /// file program is debugged.
    std::optional<RunCommand> remoteCommand;
    /// 只停在自己的程式碼 / Stop only in the user's own code.
    bool justMyCode = true;
    /// 只用在這一次的例外篩選；沒有時照使用者的設定 / Exception filters for this session only; the user's own apply without them.
    std::optional<QStringList> exceptionFilters;
    /// 連程式啟動的 Python 子程序一起偵錯（遠端主機上不支援）。
    /// Also debug the Python processes the program starts (not on a remote host).
    bool childProcesses = true;
    QStringList orderedCases;
    int targetCase = -1;
    QStringList pythonArguments;
    bool isJavaScript() const { return adapter != Adapter::Python; }
    bool isAttach() const {
        return adapter == Adapter::Chrome || (adapter == Adapter::Python && (attachPort > 0 || remote.has_value()));
    }
};

struct DebugThread {
    int id = 0;
    QString name;
    /// 子程序的識別碼；程式本身是 0 / The child process's ID; 0 is the program itself.
    qint64 process = 0;
};

/// 一層呼叫堆疊；行與欄從 0 起算 / One stack frame; line and column are 0-based.
struct DebugFrame {
    int id = 0;
    QString name;
    QString path;
    int line = 0;
    int column = 0;
};

/// 一個變數或範圍；reference 大於 0 表示可以展開 / A variable or scope; reference > 0 means it can expand.
struct DebugVariable {
    QString name;
    QString value;
    QString type;
    int reference = 0;
    QString evaluateName;
    bool readOnly = false;
    bool expandedChild = false;
};

/// 停在沒被使用者的程式碼接住的例外：測試框架會接住失敗的測試，單靠 uncaught 停不下來。只在「只停在自己的程式碼」時有效。
/// Stop where an exception leaves the user's code: a test framework catches a failing test, so uncaught alone never stops.
/// Works only when stopping in the user's own code.
inline QStringList failureFilters() {
    return {QStringLiteral("userUnhandled"), QStringLiteral("uncaught")};
}

/// 只有使用者開始除錯時才啟動對應的 DAP 轉接器。
/// Start the selected DAP adapter only when the user requests a debug session.
class DebugSession : public QObject {
    Q_OBJECT

public:
    enum class State { Idle, Starting, Running, Paused };
    static constexpr int kStopTimeoutMs = 3000;

    using VariablesHandler = std::function<void(const QList<DebugVariable>& variables)>;
    using EvaluateHandler = std::function<void(bool ok, const QString& result)>;

    explicit DebugSession(BreakpointStore* breakpoints, QObject* parent = nullptr);
    ~DebugSession() override;

    /// 開始除錯，接受請求後的啟動失敗由 finished(true) 回報。
    /// Start debugging. Launch failures after acceptance are reported through finished(true).
    bool start(const DebugLaunch& launch);
    void stop();

    State state() const { return state_; }
    bool isActive() const { return state_ != State::Idle; }
    bool isPaused() const { return state_ == State::Paused && !stopping_; }
    bool isJavaScript() const { return launch_.isJavaScript(); }
    bool isDebuggingSequence() const { return isActive() && !launch_.orderedCases.isEmpty(); }
    const PytestDebugStep& pytestStep() const { return pytestStep_; }

    void resume();
    void pause();
    void stepOver();
    void stepInto();
    void stepOut();
    /// 跑到某一行（0 起算）：設一個暫時中斷點再繼續 / Run to a line (0-based): a temporary breakpoint, then continue.
    void runToLine(const QString& path, int line);
    /// 忽略途中的中斷點跑到這一行（PyCharm 的 Force Run to Cursor）/ Run to this line ignoring breakpoints on the way.
    void forceRunToLine(const QString& path, int line);
    /// 不執行中間的程式碼，直接把執行位置移到同一個函式的另一行（只有 Python）；不行時 handler 收到原因。
    /// Move the execution point to another line of the same function without running the code between (Python
    /// only). The handler receives the reason when that is not possible.
    void jumpToLine(const QString& path, int line, QObject* context, EvaluateHandler handler);

    /// 目前這一行可以逐步進入的呼叫（Smart Step Into）/ The calls on the current line one can step into.
    struct StepTarget {
        int id = 0;
        QString label;
    };
    using StepTargetsHandler = std::function<void(const QList<StepTarget>& targets)>;
    void requestStepInTargets(QObject* context, StepTargetsHandler handler);
    void stepIntoTarget(int targetId);

    /// 停下來的程序的執行緒 / The threads of every stopped process.
    QList<DebugThread> threads() const;
    int currentThread() const { return currentThread_; }
    qint64 currentProcess() const;
    QList<DebugFrame> frames() const { return frames_; }
    int currentFrame() const { return currentFrame_; }
    void selectThread(int threadId, qint64 process = 0);
    void selectFrame(int index);

    void fetchVariables(int reference, QObject* context, VariablesHandler handler);
    void requestJavaScriptType(int reference, QObject* context, std::function<void(const DebugFrame&)> handler);
    /// frame 是 -1 時用目前選的一層 / A frame of -1 is the selected one.
    void evaluate(const QString& expression, QObject* context, EvaluateHandler handler, int frame = -1);
    /// 讀某一層的區域變數，不改變使用者選的那一層；沒有停下來時收到空的清單。
    /// Read a frame's locals without changing the frame the user selected. The list is empty when the program is not stopped.
    void inspectFrame(int index, QObject* context, VariablesHandler handler);
    /// 停下來的原因，例如 breakpoint，或例外的種類與訊息 / Why it stopped: breakpoint, say, or an exception's type and message.
    QString stopReason() const;
    /// 監看運算式：和 evaluate 一樣，但用 watch 情境，不會在主控台留下輸出。
    /// A watch expression: like evaluate, in the watch context, which leaves nothing in the console.
    void evaluateWatch(const QString& expression, QObject* context, EvaluateHandler handler);
    /// 改變數值（parentReference 是它所在範圍或物件）/ Change a variable (parentReference is its scope or object).
    void setVariable(int parentReference, const QString& name, const QString& value, QObject* context,
                     EvaluateHandler handler);

    /// 例外中斷點的篩選：raised（每次丟出）與 uncaught（沒被接住）/ Exception breakpoint filters: raised and uncaught.
    void setExceptionFilters(const QStringList& filters);
    QStringList exceptionFilters() const { return exceptionFilters_; }

    /// 轉接器的錯誤輸出，用來判斷啟動失敗的原因（例如沒有安裝 debugpy）。
    /// The adapter's error output, to tell why a start failed (debugpy missing, say).
    QString errorOutput() const;

signals:
    void stateChanged(je::DebugSession::State state);
    void pytestStepChanged();
    void threadsChanged();
    void framesChanged();
    void scopesChanged(const QList<je::DebugVariable>& scopes);
    /// 執行停在這裡（行從 0 起算）/ Execution stopped here (0-based line).
    void locationReached(const QString& path, int line);
    void output(const QString& text, const QString& category);
    /// failedToStart 包含初始化與啟動目標的錯誤。/ failedToStart covers initialization and launch failures.
    void finished(bool failedToStart);

private:
    void setState(State state);
    bool startAdapter(const QStringList& command, const QByteArray& input = {});
    void prepareNodeAdapter();
    void preparePytestAdapter();
    void requestPytestStep();
    void prepareRemoteAdapter();
    void failStart(const QString& message);
    void sendLaunch();
    QString adapterError(const QString& message) const;
    QJsonObject launchArguments() const;
    void onEvent(DebugTarget* target, const QString& name, const QJsonObject& body);
    void onInitializedEvent(DebugTarget* target);
    void onStopped(DebugTarget* target, const QJsonObject& body);
    void onContinued(DebugTarget* target);
    void onTerminated(DebugTarget* target);
    void onAdapterExited();
    // 多個程序（DebugTargets.cpp）/ Several processes (DebugTargets.cpp)
    DapClient* client() const;
    DebugTarget* addTarget(qint64 process);
    void removeChild(DebugTarget* target);
    void attachChild(const QJsonObject& body);
    /// 接上不偵錯的子程序再立刻放開，讓它自由執行 / Attach to a child that is not debugged and let go at once, so it runs freely.
    void releaseChild(const QJsonObject& body);
    void switchTo(DebugTarget* target);
    void showNextStopped();
    void broadcast(const QString& command, const QJsonObject& arguments);
    QJsonObject breakpointArguments(const QString& path) const;
    QJsonObject functionBreakpointArguments() const;
    QJsonObject exceptionArguments() const;
    void sendBreakpoints(const QString& path);
    void sendAllBreakpoints();
    void requestThreads(DebugTarget* target);
    void requestStackTrace();
    void clearFrames();
    void requestScopes();
    void sendStep(const QString& command);
    void removeTemporaryBreakpointHit();
    int frameId() const;

    BreakpointStore* breakpoints_;
    /// 第一個是程式本身，其餘是它的子程序 / The first is the program itself; the rest are its child processes.
    QList<DebugTarget*> targets_;
    /// 畫面上顯示、逐步執行所作用的程序 / The process on screen, which stepping applies to.
    DebugTarget* current_ = nullptr;
    /// 逐步執行遲遲沒停時，改顯示另一個已經停下來的程序。
    /// Shows another stopped process when a step does not stop soon.
    QTimer* nextStopTimer_ = nullptr;
    bool programEnded_ = false;
    DebugLaunch launch_;
    ConsoleDirectory pytestDirectory_;
    PytestDebugStep pytestStep_;
    quint64 pytestRevision_ = 0;
    int lastStep_ = 0;
    int stepHits_ = 0;
    State state_ = State::Idle;
    bool launchFailed_ = false;
    bool stopping_ = false;
    /// 正在背景找 Node.js 並寫出轉接器檔案 / Node.js and the adapter file are being prepared on a worker.
    bool preparing_ = false;
    quint64 startGeneration_ = 0;
    QTimer* drainLimit_ = nullptr;
    QTimer* drainTimer_ = nullptr;
    QList<DebugFrame> frames_;
    int currentThread_ = 0;
    int currentFrame_ = -1;
    quint64 frameRevision_ = 0;
    QString temporaryPath_;
    int temporaryLine_ = -1;
    bool forceRun_ = false;
    QStringList exceptionFilters_{QStringLiteral("uncaught")};
};

}  // namespace je
