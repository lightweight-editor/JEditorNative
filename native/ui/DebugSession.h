#pragma once

#include "core/RemoteHost.h"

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
    bool isJavaScript() const { return adapter != Adapter::Python; }
    bool isAttach() const {
        return adapter == Adapter::Chrome || (adapter == Adapter::Python && (attachPort > 0 || remote.has_value()));
    }
};

struct DebugThread {
    int id = 0;
    QString name;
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
};

/// 只有使用者開始除錯時才啟動對應的 DAP 轉接器。
/// Start the selected DAP adapter only when the user requests a debug session.
class DebugSession : public QObject {
    Q_OBJECT

public:
    enum class State { Idle, Starting, Running, Paused };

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

    void resume();
    void pause();
    void stepOver();
    void stepInto();
    void stepOut();
    /// 跑到某一行（0 起算）：設一個暫時中斷點再繼續 / Run to a line (0-based): a temporary breakpoint, then continue.
    void runToLine(const QString& path, int line);
    /// 忽略途中的中斷點跑到這一行（PyCharm 的 Force Run to Cursor）/ Run to this line ignoring breakpoints on the way.
    void forceRunToLine(const QString& path, int line);

    /// 目前這一行可以逐步進入的呼叫（Smart Step Into）/ The calls on the current line one can step into.
    struct StepTarget {
        int id = 0;
        QString label;
    };
    using StepTargetsHandler = std::function<void(const QList<StepTarget>& targets)>;
    void requestStepInTargets(QObject* context, StepTargetsHandler handler);
    void stepIntoTarget(int targetId);

    QList<DebugThread> threads() const { return threads_; }
    int currentThread() const { return currentThread_; }
    QList<DebugFrame> frames() const { return frames_; }
    int currentFrame() const { return currentFrame_; }
    void selectThread(int threadId);
    void selectFrame(int index);

    void fetchVariables(int reference, QObject* context, VariablesHandler handler);
    void requestJavaScriptType(int reference, QObject* context, std::function<void(const DebugFrame&)> handler);
    void evaluate(const QString& expression, QObject* context, EvaluateHandler handler);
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
    bool startAdapter(const QStringList& command);
    void prepareNodeAdapter();
    void prepareRemoteAdapter();
    void failStart(const QString& message);
    void sendLaunch();
    QString adapterError(const QString& message) const;
    QJsonObject launchArguments() const;
    void onEvent(const QString& name, const QJsonObject& body);
    void onInitializedEvent();
    void onStopped(const QJsonObject& body);
    void onAdapterExited();
    void sendBreakpoints(const QString& path);
    void requestThreads();
    void requestStackTrace();
    void clearFrames();
    void requestScopes();
    void sendStep(const QString& command);
    void removeTemporaryBreakpointHit();
    int frameId() const;

    BreakpointStore* breakpoints_;
    DapClient* client_;
    DebugLaunch launch_;
    State state_ = State::Idle;
    bool initialized_ = false;
    bool launchFailed_ = false;
    bool stopping_ = false;
    /// 正在背景找 Node.js 並寫出轉接器檔案 / Node.js and the adapter file are being prepared on a worker.
    bool preparing_ = false;
    quint64 startGeneration_ = 0;
    QTimer* drainLimit_ = nullptr;
    QTimer* drainTimer_ = nullptr;
    QList<DebugThread> threads_;
    QList<DebugFrame> frames_;
    int currentThread_ = 0;
    int currentFrame_ = -1;
    quint64 frameRevision_ = 0;
    QString temporaryPath_;
    int temporaryLine_ = -1;
    bool forceRun_ = false;
    bool stoppedAtBreakpoint_ = false;
    QStringList exceptionFilters_{QStringLiteral("uncaught")};
};

}  // namespace je
