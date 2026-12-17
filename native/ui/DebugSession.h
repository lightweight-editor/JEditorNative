#pragma once

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <functional>

namespace je {

class BreakpointStore;
class DapClient;

/// 要除錯的程式：腳本或模組（二選一）、參數、工作目錄與環境變數。
/// What to debug: a script or a module (one of them), arguments, working directory and environment.
struct DebugLaunch {
    QString python;
    QString program;
    QString module;
    QStringList arguments;
    QString workingDirectory;
    /// 空的表示沿用系統環境 / Empty means the system environment.
    QProcessEnvironment environment;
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
};

/// 一次 Python 除錯工作階段：透過 debugpy 的 DAP 轉接器啟動程式、設中斷點、逐步執行與查看變數。
/// One Python debug session: launches the program through debugpy's DAP adapter, sets
/// breakpoints, steps and inspects variables. Nothing runs until start() is called.
class DebugSession : public QObject {
    Q_OBJECT

public:
    enum class State { Idle, Starting, Running, Paused };

    using VariablesHandler = std::function<void(const QList<DebugVariable>& variables)>;
    using EvaluateHandler = std::function<void(bool ok, const QString& result)>;

    explicit DebugSession(BreakpointStore* breakpoints, QObject* parent = nullptr);
    ~DebugSession() override;

    /// 開始除錯；轉接器無法啟動時回傳 false 並送出 finished(true)。
    /// Start debugging; false (and finished(true)) when the adapter cannot start.
    bool start(const DebugLaunch& launch);
    void stop();

    State state() const { return state_; }
    bool isActive() const { return state_ != State::Idle; }
    bool isPaused() const { return state_ == State::Paused; }

    void resume();
    void pause();
    void stepOver();
    void stepInto();
    void stepOut();
    /// 跑到某一行（0 起算）：設一個暫時中斷點再繼續 / Run to a line (0-based): a temporary breakpoint, then continue.
    void runToLine(const QString& path, int line);

    QList<DebugThread> threads() const { return threads_; }
    int currentThread() const { return currentThread_; }
    QList<DebugFrame> frames() const { return frames_; }
    int currentFrame() const { return currentFrame_; }
    void selectThread(int threadId);
    void selectFrame(int index);

    void fetchVariables(int reference, QObject* context, VariablesHandler handler);
    void evaluate(const QString& expression, QObject* context, EvaluateHandler handler);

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
    /// 工作階段結束；failedToStart 表示轉接器還沒回應 initialize 就結束了。
    /// The session ended; failedToStart means the adapter ended before answering initialize.
    void finished(bool failedToStart);

private:
    void setState(State state);
    void sendLaunch();
    QJsonObject launchArguments() const;
    void onEvent(const QString& name, const QJsonObject& body);
    void onInitializedEvent();
    void onStopped(const QJsonObject& body);
    void onAdapterExited();
    void sendBreakpoints(const QString& path);
    void requestThreads();
    void requestStackTrace();
    void sendStep(const QString& command);
    int frameId() const;

    BreakpointStore* breakpoints_;
    DapClient* client_;
    DebugLaunch launch_;
    State state_ = State::Idle;
    bool initialized_ = false;
    QList<DebugThread> threads_;
    QList<DebugFrame> frames_;
    int currentThread_ = 0;
    int currentFrame_ = -1;
    QString temporaryPath_;
    int temporaryLine_ = -1;
};

}  // namespace je
