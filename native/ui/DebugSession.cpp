#include "ui/DebugSession.h"

#include "core/BreakpointStore.h"
#include "core/DapClient.h"
#include "core/DebugBridge.h"
#include "core/JavaScriptDebug.h"
#include "core/LspTypes.h"
#include "core/RemoteRun.h"
#include "ui/DebugTarget.h"

#include <QDir>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kStopTimeoutMs = 3000;
#ifdef Q_OS_WIN
constexpr bool kSystemForks = false;
#else
constexpr bool kSystemForks = true;
#endif
// terminated 之後等輸出安靜下來才中斷連線：這麼久沒有新輸出就算收完，最多等到上限
// After terminated, disconnect once the output goes quiet: this long without new output counts as
// drained, up to the cap.
constexpr int kDrainQuietMs = 500;
constexpr int kDrainLimitMs = 3000;
constexpr int kMaxFrames = 200;
// 逐步執行多半立刻停下；超過這段時間還在跑（例如在等停住的子程序），就改顯示另一個停住的程序
// A step usually stops at once. One still running after this long, waiting for a paused child say, gives way to
// another stopped process.
constexpr int kNextStopMs = 700;

DebugVariable variableFrom(const QJsonObject& object) {
    const auto hint = object.value("presentationHint").toObject();
    return {object.value("name").toString(), object.value("value").toString(), object.value("type").toString(),
            object.value("variablesReference").toInt(), object.value("evaluateName").toString(),
            hint.value("kind") == "virtual" || hint.value("attributes").toArray().contains("readOnly")};
}

DebugFrame frameFrom(const QJsonObject& object) {
    // DAP 的行與欄從 1 起算（initialize 時這樣約定），編輯器從 0 起算
    // DAP lines and columns start at 1 (as agreed in initialize); the editor's start at 0.
    return {object.value("id").toInt(), object.value("name").toString(),
            object.value("source").toObject().value("path").toString(), object.value("line").toInt() - 1,
            std::max(0, object.value("column").toInt() - 1)};
}

}  // namespace

QProcessEnvironment adapterEnvironment(const DebugLaunch& launch) {
    auto environment = launch.environment.isEmpty() ? QProcessEnvironment::systemEnvironment() : launch.environment;
    if (launch.isJavaScript()) {
        // 外部預載模組和代理設定不能攔截本機偵錯通道。
        // Keep preload hooks and proxy settings out of the local inspector connection.
        for (const auto* name : {"NODE_OPTIONS", "NODE_PATH", "NODE_USE_ENV_PROXY"}) {
            environment.remove(QString::fromLatin1(name));
        }
    } else {
        environment.insert("PYTHONUNBUFFERED", "1");
        environment.insert("PYTHONIOENCODING", "utf-8");
        environment.insert("PYDEVD_DISABLE_FILE_VALIDATION", "1");
    }
    return environment;
}

namespace {

QString nodeError(const JavaScriptAdapterLaunch& prepared) {
    using Error = JavaScriptAdapterLaunch::Error;
    switch (prepared.error) {
    case Error::NodeMissing:
        return DebugSession::tr("Node.js was not found on PATH outside the project. Install it or choose it in "
                                "Run › Node.js Interpreter…");
    case Error::NodeInvalid:
        return DebugSession::tr("The chosen Node.js is not an executable file: %1. Choose another in "
                                "Run › Node.js Interpreter…")
            .arg(QDir::toNativeSeparators(prepared.node));
    case Error::Script:
        return DebugSession::tr("Could not write the JavaScript debug adapter to the temporary folder.");
    case Error::None:
        break;
    }
    return {};
}

}  // namespace

DebugSession::DebugSession(BreakpointStore* breakpoints, QObject* parent)
    : QObject(parent), breakpoints_(breakpoints), nextStopTimer_(new QTimer(this)), drainLimit_(new QTimer(this)),
      drainTimer_(new QTimer(this)) {
    current_ = addTarget(0);
    nextStopTimer_->setSingleShot(true);
    nextStopTimer_->setInterval(kNextStopMs);
    connect(nextStopTimer_, &QTimer::timeout, this, &DebugSession::showNextStopped);
    drainLimit_->setSingleShot(true);
    connect(drainLimit_, &QTimer::timeout, this, &DebugSession::stop);
    drainTimer_->setSingleShot(true);
    drainTimer_->setInterval(kDrainQuietMs);
    connect(drainTimer_, &QTimer::timeout, this, &DebugSession::stop);
    connect(breakpoints_, &BreakpointStore::changed, this, &DebugSession::sendBreakpoints);
    connect(breakpoints_, &BreakpointStore::functionsChanged, this, [this] {
        if (!isJavaScript()) {
            broadcast("setFunctionBreakpoints", functionBreakpointArguments());
        }
    });
    connect(breakpoints_, &BreakpointStore::mutedChanged, this, &DebugSession::sendAllBreakpoints);
}

DebugSession::~DebugSession() = default;

QString DebugSession::errorOutput() const {
    return targets_.first()->client->errorOutput();
}

QString DebugSession::adapterError(const QString& message) const {
    if (!isJavaScript()) {
        return message;
    }
    if (message == "runtime" || message == "debug adapter exited") {
        return tr("This Node.js cannot run the debugger. Install Node.js with built-in WebSocket support or "
                  "choose another in Run › Node.js Interpreter…");
    }
    if (message == "endpoint" || message == "connect") {
        return tr("Cannot connect to the local debugger. Check the WebSocket endpoint.");
    }
    if (message == "page") {
        return tr("Use a local development page or a file in this project.");
    }
    if (message == "script" || message == "launch") {
        return tr("Cannot start this JavaScript file in Node.js.");
    }
    if (message == "expression") {
        return tr("JavaScript evaluation failed in the selected frame.");
    }
    if (message == "readonly") {
        return tr("This JavaScript value is read-only.");
    }
    if (message == "timeout") {
        return tr("The JavaScript debugger timed out.");
    }
    return tr("The JavaScript debugger could not complete the request.");
}

void DebugSession::setState(State state) {
    if (state_ != state) {
        state_ = state;
        if (state != State::Paused && !launch_.orderedCases.isEmpty()) {
            ++pytestRevision_;
            pytestStep_ = {};
            if (state == State::Idle) {
                pytestDirectory_.reset();
                launch_ = {};
                lastStep_ = stepHits_ = 0;
            }
        }
        emit stateChanged(state);
    }
}

bool DebugSession::start(const DebugLaunch& launch) {
    if (isActive()) {
        return false;
    }
    launch_ = launch;
    targets_.first()->reset();
    launchFailed_ = false;
    programEnded_ = false;
    forceRun_ = false;
    currentThread_ = 0;
    frames_.clear();
    currentFrame_ = -1;
    temporaryPath_.clear();
    if (launch.adapter == DebugLaunch::Adapter::Chrome && !isChromePageEndpoint(launch.endpoint)) {
        launch_.endpoint.clear();
        emit output(adapterError("endpoint") + u'\n', "stderr");
        emit finished(true);
        return false;
    }
    setState(State::Starting);
    if (!launch_.orderedCases.isEmpty()) {
        preparePytestAdapter();
        return true;
    }
    if (isJavaScript()) {
        prepareNodeAdapter();
        return true;
    }
    if (launch_.remote) {
        prepareRemoteAdapter();
        return true;
    }
    if (launch_.isAttach()) {
        // 執行中的程式已經有自己的轉接器，直接連過去；另外啟動一個的話，它只會等別人連進來
        // The running program already has an adapter, so connect to it. A new one would only wait for a connection.
        const QString host = launch_.attachHost.isEmpty() ? QStringLiteral("127.0.0.1") : launch_.attachHost;
        return startAdapter(debugBridgeCommand(launch_.python, host, launch_.attachPort));
    }
    return startAdapter({launch.python, "-m", "debugpy.adapter"});
}

void DebugSession::preparePytestAdapter() {
    const auto count = launch_.orderedCases.size();
    const auto first = launch_.arguments.size() - count;
    if (isJavaScript() || launch_.isAttach() || launch_.module != "pytest" || first < 0 ||
        launch_.targetCase < -1 || launch_.targetCase >= count || launch_.arguments.mid(first) != launch_.orderedCases) {
        failStart(tr("The local pytest sequence could not be prepared."));
        return;
    }
    preparing_ = true;
    const quint64 generation = ++startGeneration_;
    auto* watcher = new QFutureWatcher<ConsoleDirectory>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation, first] {
        watcher->deleteLater();
        if (generation != startGeneration_ || !preparing_) {
            return;
        }
        preparing_ = false;
        pytestDirectory_ = watcher->result();
        if (!pytestDirectory_) {
            failStart(tr("The local pytest sequence could not be prepared."));
            return;
        }
        launch_.module.clear();
        launch_.program = pytestDirectory_->filePath(QLatin1StringView(kPytestDebugScript));
        launch_.arguments.resize(first);
        launch_.childProcesses = false;
        startAdapter({launch_.python, "-m", "debugpy.adapter"});
    });
    watcher->setFuture(preparePytestDebug(launch_.orderedCases));
}

void DebugSession::requestPytestStep() {
    const auto revision = ++pytestRevision_;
    auto* watcher = new QFutureWatcher<PytestDebugStep>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, revision] {
        watcher->deleteLater();
        if (!isPaused() || revision != pytestRevision_) {
            return;
        }
        pytestStep_ = watcher->result();
        if (pytestStep_.number > 0) {
            if (std::exchange(lastStep_, pytestStep_.number) != pytestStep_.number) {
                stepHits_ = 0;
            }
            pytestStep_.hits = ++stepHits_;
        }
        emit pytestStepChanged();
    });
    watcher->setFuture(QtConcurrent::run(readPytestDebugStep, pytestDirectory_, launch_.orderedCases,
                                         launch_.targetCase, launch_.workingDirectory));
}

void DebugSession::prepareNodeAdapter() {
    // 找 Node.js 與寫出轉接器檔案都要碰磁碟，放到工作執行緒；期間停止或重新開始會讓這次結果作廢。
    // Resolving Node.js and writing the adapter file touch the disk, so a worker does it. A stop or a
    // new start meanwhile makes this result stale.
    preparing_ = true;
    const quint64 generation = ++startGeneration_;
    auto* watcher = new QFutureWatcher<JavaScriptAdapterLaunch>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation] {
        watcher->deleteLater();
        if (generation != startGeneration_ || !preparing_) {
            return;
        }
        preparing_ = false;
        const JavaScriptAdapterLaunch prepared = watcher->result();
        if (prepared.command.isEmpty()) {
            failStart(nodeError(prepared));
        } else {
            startAdapter(prepared.command);
        }
    });
    const QString path = adapterEnvironment(launch_).value(QStringLiteral("PATH"));
    watcher->setFuture(QtConcurrent::run(je::prepareJavaScriptAdapter, nodeExecutableSetting(),
                                         launch_.workingDirectory, path));
}

void DebugSession::prepareRemoteAdapter() {
    // 遠端除錯：SSH（或 docker exec）執行的轉接程式在遠端啟動 debugpy，並把這條連線的 stdin/stdout 接到它的轉接器，
    // 所以 DAP 直接走這個程序。找用戶端與讀取轉接程式在工作執行緒做；期間停止或重新開始會讓結果作廢。
    // Remote debugging: the helper that SSH (or docker exec) runs starts debugpy on the host and joins this
    // connection's stdin and stdout to its adapter, so DAP flows straight through this process. Finding the client
    // and reading the helper happen on a worker; a stop or a new start meanwhile makes the result stale.
    preparing_ = true;
    const quint64 generation = ++startGeneration_;
    const RemoteHost& host = *launch_.remote;
    RemoteRequest request = launch_.remoteCommand
        ? remoteRunRequest(*launch_.remoteCommand, {}, true)
        : RemoteRequest{host, RemoteRequest::Action::Debug, host.relativeFile(launch_.program), launch_.arguments};
    auto* watcher = new QFutureWatcher<RemoteResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation] {
        watcher->deleteLater();
        if (generation != startGeneration_ || !preparing_) {
            return;
        }
        preparing_ = false;
        if (watcher->future().resultCount() == 0) {
            failStart(tr("The remote debug session could not be prepared."));
            return;
        }
        const RemoteResult result = watcher->result();
        if (!result.error.isEmpty()) {
            failStart(result.error);
            return;
        }
        launch_.environment = result.command.environment;
        launch_.workingDirectory = result.command.workingDirectory;
        startAdapter(QStringList{result.command.program} + result.command.arguments, result.command.input);
    });
    watcher->setFuture(startRemoteRequest(std::move(request)));
}

void DebugSession::failStart(const QString& message) {
    launch_.endpoint.clear();
    emit output(message + u'\n', "stderr");
    setState(State::Idle);
    emit finished(true);
}

bool DebugSession::startAdapter(const QStringList& command, const QByteArray& input) {
    DebugTarget* program = targets_.first();
    if (!program->client->start(command, launch_.workingDirectory, adapterEnvironment(launch_), input)) {
        launch_.endpoint.clear();
        setState(State::Idle);
        emit finished(true);
        return false;
    }
    const QJsonObject arguments = initializeArguments(isJavaScript());
    program->client->request("initialize", arguments, this, [this, program](bool success, const QJsonObject&, const QString& message) {
        if (!success && !stopping_) {
            launchFailed_ = true;
            emit output(tr("The debug adapter refused to start: %1\n").arg(adapterError(message)), "stderr");
            stop();
            return;
        }
        program->initialized = success;
        if (!stopping_) {
            sendLaunch();
        }
    });
    return true;
}

QJsonObject DebugSession::launchArguments() const {
    if (launch_.adapter == DebugLaunch::Adapter::Chrome) {
        return {{"cwd", launch_.workingDirectory}, {"endpoint", launch_.endpoint}};
    }
    if (launch_.adapter == DebugLaunch::Adapter::Node) {
        return {{"cwd", launch_.workingDirectory}, {"program", launch_.program},
                {"args", QJsonArray::fromStringList(launch_.arguments)}};
    }
    if (launch_.remote) {
        QJsonObject arguments = remoteDebugAttachArguments(*launch_.remote);
        arguments.insert("justMyCode", launch_.justMyCode);
        return arguments;
    }
    if (launch_.isAttach()) {
        const QString host = launch_.attachHost.isEmpty() ? QStringLiteral("127.0.0.1") : launch_.attachHost;
        return {{"type", "python"},
                {"request", "attach"},
                {"name", "JEditor Native"},
                {"connect", QJsonObject{{"host", host}, {"port", launch_.attachPort}}},
                {"justMyCode", launch_.justMyCode},
                {"redirectOutput", true}};
    }
    QJsonObject arguments{{"type", "python"},
                          {"request", "launch"},
                          {"name", "JEditor Native"},
                          {"python", QJsonArray{launch_.python}},
                          {"args", QJsonArray::fromStringList(launch_.arguments)},
                          {"cwd", launch_.workingDirectory},
                          {"justMyCode", launch_.justMyCode},
                          {"console", "internalConsole"},
                          {"redirectOutput", true},
                          {"showReturnValue", true},
                          // 開著的時候，每個 Python 子程序都停住等偵錯用戶端連上（attachChild 或 releaseChild）。
                          // 能 fork 的系統上不能關：fork 出來的子程序帶著中斷點，卻沒有偵錯器會讓它繼續，程式永遠跑不完
                          // When on, every Python child process waits for a debug client (attachChild or releaseChild).
                          // It cannot be off where fork exists: a forked child inherits the breakpoints but no debugger
                          // that would resume it, so the program never finishes.
                          {"subProcess", launch_.childProcesses || kSystemForks}};
    if (!launch_.pythonArguments.isEmpty()) {
        arguments.insert("pythonArgs", QJsonArray::fromStringList(launch_.pythonArguments));
    }
    if (pytestDirectory_) {
        // pytest 以 SystemExit 回傳失敗碼，不能在暫存入口再停一次。
        // Keep pytest's failing exit code without stopping again on SystemExit in the temporary entry point.
        const QJsonObject wrapper{{"path", QDir::toNativeSeparators(launch_.program)}, {"include", false}};
        arguments.insert("rules", QJsonArray{wrapper});
    }
    if (!launch_.module.isEmpty()) {
        arguments.insert("module", launch_.module);
    } else {
        arguments.insert("program", QDir::toNativeSeparators(launch_.program));
    }
    return arguments;
}

void DebugSession::sendLaunch() {
    // debugpy 要等 configurationDone 之後才回覆 launch，所以不能等它的回應再設中斷點
    // debugpy answers launch only after configurationDone, so breakpoints cannot wait for that answer.
    const QString command = launch_.isAttach() ? QStringLiteral("attach") : QStringLiteral("launch");
    targets_.first()->client->request(command, launchArguments(), this, [this](bool success, const QJsonObject&, const QString& message) {
        if (!success && !stopping_) {
            launchFailed_ = true;
            emit output(tr("Could not launch: %1\n").arg(adapterError(message)), "stderr");
            stop();
        }
    });
    launch_.endpoint.clear();
}

void DebugSession::onEvent(DebugTarget* target, const QString& name, const QJsonObject& body) {
    if (stopping_ && name != "output" && name != "exited") {
        return;
    }
    if (name == "initialized") {
        onInitializedEvent(target);
    } else if (name == "stopped") {
        onStopped(target, body);
    } else if (name == "continued") {
        onContinued(target);
    } else if (name == "debugpyAttach") {
        attachChild(body);
    } else if (name == "output") {
        const QString category = body.value("category").toString();
        if (category != "telemetry") {
            emit output(body.value("output").toString(), category);
        }
        if (drainLimit_->isActive()) {
            drainTimer_->start();
        }
    } else if (name == "exited") {
        emit output(tr("\nProcess finished with exit code %1\n").arg(body.value("exitCode").toInt()), "console");
    } else if (name == "terminated") {
        onTerminated(target);
    }
}

void DebugSession::onTerminated(DebugTarget* target) {
    if (target == targets_.first()) {
        programEnded_ = true;
    } else {
        removeChild(target);
    }
    // 程式結束後子程序可能還在跑，等它們也結束 / Child processes can outlive the program; wait for them too.
    if (!programEnded_ || targets_.size() > 1 || drainLimit_->isActive()) {
        return;
    }
    // 程式最後的輸出可能在 terminated 之後才送到（走另一條管道）：等輸出安靜下來再中斷連線，否則最後幾行會不見
    // The program's last output can arrive after terminated, through another channel: wait for the output to go
    // quiet before disconnecting, or the final lines would be lost.
    drainLimit_->start(kDrainLimitMs);
    drainTimer_->start();
}

void DebugSession::onInitializedEvent(DebugTarget* target) {
    DapClient* const adapter = target->client;
    for (const QString& path : breakpoints_->paths()) {
        if (isJavaScript() == isJavaScriptFile(path)) {
            adapter->request("setBreakpoints", breakpointArguments(path), this, {});
        }
    }
    if (!isJavaScript()) {
        adapter->request("setFunctionBreakpoints", functionBreakpointArguments(), this, {});
    }
    // 像 PyCharm：預設未處理的例外會停下來 / As in PyCharm, an uncaught exception stops execution by default.
    adapter->request("setExceptionBreakpoints", exceptionArguments(), this, {});
    adapter->request("configurationDone", {}, this, {});
    if (target == targets_.first()) {
        setState(State::Running);
    }
}

void DebugSession::onStopped(DebugTarget* target, const QJsonObject& body) {
    const QString reason = body.value("reason").toString();
    target->stopped = true;
    target->atBreakpoint = reason == QStringLiteral("breakpoint");
    target->byPause = reason == QStringLiteral("pause");
    QStringList parts{reason};
    for (const char* key : {"text", "description"}) {
        if (const QString part = body.value(QLatin1String(key)).toString().trimmed(); !part.isEmpty() && !parts.contains(part)) {
            parts.append(part);
        }
    }
    target->stopReason = parts.join(QStringLiteral(": "));
    if (body.contains("threadId")) {
        target->thread = body.value("threadId").toInt();
    }
    if (!temporaryPath_.isEmpty()) {
        // 跑到游標處的暫時中斷點用一次就拿掉 / The run-to-cursor breakpoint is used once, then removed.
        const QString path = std::exchange(temporaryPath_, QString());
        sendBreakpoints(path);
    }
    if (std::exchange(forceRun_, false)) {
        // 強制跑到游標處時暫停了其他中斷點，停下來後送回去 / Force Run to Cursor held the others back; restore them.
        sendAllBreakpoints();
    }
    if (target != current_ && (isPaused() || nextStopTimer_->isActive())) {
        // 使用者正在看另一個程序：這一個留在執行緒清單裡等 / The user is looking at another process; this one waits
        // in the thread list.
        requestThreads(target);
        return;
    }
    switchTo(target);
    if (pytestDirectory_ && target == targets_.first()) {
        requestPytestStep();
    }
}

void DebugSession::onContinued(DebugTarget* target) {
    target->stopped = false;
    if (target != current_) {
        emit threadsChanged();
        return;
    }
    clearFrames();
    setState(State::Running);
    showNextStopped();
}

void DebugSession::clearFrames() {
    ++frameRevision_;
    currentFrame_ = -1;
    if (!frames_.isEmpty()) {
        frames_.clear();
        emit framesChanged();
    }
}

void DebugSession::requestStackTrace() {
    clearFrames();
    const QJsonObject arguments{{"threadId", currentThread_}, {"startFrame", 0}, {"levels", kMaxFrames}};
    const auto revision = frameRevision_;
    client()->request("stackTrace", arguments, this, [this, revision](bool success, const QJsonObject& body, const QString&) {
        if (revision != frameRevision_ || !isPaused()) {
            return;
        }
        if (success) {
            for (const QJsonValue& value : body.value("stackFrames").toArray()) {
                frames_.append(frameFrom(value.toObject()));
            }
        }
        emit framesChanged();
        removeTemporaryBreakpointHit();
        // 第一個有原始碼的框架才是使用者要看的地方 / The first frame with a source is where the user looks.
        for (int i = 0; i < frames_.size(); ++i) {
            if (!frames_[i].path.isEmpty()) {
                selectFrame(i);
                return;
            }
        }
        emit scopesChanged({});
    });
}

void DebugSession::selectFrame(int index) {
    if (!isPaused() || index < 0 || index >= frames_.size()) {
        return;
    }
    // 轉接器可能重用 frameId。先移除上一個框架的操作再等新的範圍回覆。
    // Adapters can reuse frame IDs. Retire the old frame's actions before waiting for new scopes.
    const auto revision = ++frameRevision_;
    const auto previous = std::exchange(currentFrame_, index);
    const auto frame = frames_[index];
    if (previous >= 0) {
        emit scopesChanged({});
    }
    if (!frame.path.isEmpty()) {
        emit locationReached(frame.path, frame.line);
    }
    if (revision == frameRevision_) {
        requestScopes();
    }
}

void DebugSession::requestScopes() {
    const auto revision = frameRevision_;
    const auto receive = [this, revision](bool success, const QJsonObject& body, const QString&) {
        if (revision != frameRevision_ || !isPaused()) {
            return;
        }
        QList<DebugVariable> scopes;
        if (success) {
            for (const QJsonValue& value : body.value("scopes").toArray()) {
                scopes.append(variableFrom(value.toObject()));
            }
        }
        emit scopesChanged(scopes);
    };
    client()->request("scopes", {{"frameId", frameId()}}, this, receive);
}

void DebugSession::fetchVariables(int reference, QObject* context, VariablesHandler handler) {
    if (!isPaused() || reference <= 0) {
        return;
    }
    client()->request("variables", {{"variablesReference", reference}}, context,
                     [handler](bool success, const QJsonObject& body, const QString&) {
                         QList<DebugVariable> variables;
                         if (success) {
                             for (const QJsonValue& value : body.value("variables").toArray()) {
                                 variables.append(variableFrom(value.toObject()));
                             }
                         }
                         handler(variables);
                     });
}

int DebugSession::frameId() const {
    return currentFrame_ >= 0 && currentFrame_ < frames_.size() ? frames_[currentFrame_].id : -1;
}

void DebugSession::requestJavaScriptType(int reference, QObject* context, std::function<void(const DebugFrame&)> handler) {
    if (!isPaused() || !isJavaScript() || reference <= 0) {
        handler({});
        return;
    }
    client()->request("jeditor/typeSource", {{"variablesReference", reference}}, context,
                     [handler](bool success, const QJsonObject& body, const QString&) {
                         handler(success ? frameFrom(body) : DebugFrame{});
                     });
}

QString DebugSession::stopReason() const {
    return current_->stopReason;
}

void DebugSession::inspectFrame(int index, QObject* context, VariablesHandler handler) {
    if (!isPaused() || index < 0 || index >= frames_.size()) {
        handler({});
        return;
    }
    client()->request("scopes", {{"frameId", frames_[index].id}}, context,
                      [this, context, handler](bool success, const QJsonObject& body, const QString&) {
                          // 第一個範圍是區域變數 / The first scope holds the locals.
                          const int reference = success ? variableFrom(body.value("scopes").toArray().first().toObject()).reference : 0;
                          if (!isPaused() || reference <= 0) {
                              handler({});
                          } else {
                              fetchVariables(reference, context, handler);
                          }
                      });
}

void DebugSession::evaluate(const QString& expression, QObject* context, EvaluateHandler handler, int frame) {
    if (!isActive() || !current_->initialized) {
        handler(false, tr("No debug session"));
        return;
    }
    QJsonObject arguments{{"expression", expression}, {"context", "repl"}};
    const int id = frame >= 0 && frame < frames_.size() ? frames_[frame].id : frameId();
    if (isPaused() && id >= 0) {
        arguments.insert("frameId", id);
    }
    client()->request("evaluate", arguments, context, [this, handler](bool success, const QJsonObject& body, const QString& message) {
        handler(success, success ? body.value("result").toString() : adapterError(message));
    });
}

void DebugSession::evaluateWatch(const QString& expression, QObject* context, EvaluateHandler handler) {
    if (!isPaused() || frameId() < 0) {
        handler(false, tr("Not available while running"));
        return;
    }
    const QJsonObject arguments{{"expression", expression}, {"context", "watch"}, {"frameId", frameId()}};
    client()->request("evaluate", arguments, context, [this, handler](bool success, const QJsonObject& body, const QString& message) {
        handler(success, success ? body.value("result").toString() : adapterError(message));
    });
}

void DebugSession::setVariable(int parentReference, const QString& name, const QString& value, QObject* context,
                               EvaluateHandler handler) {
    if (!isPaused() || parentReference <= 0) {
        handler(false, tr("Values can be changed only while paused"));
        return;
    }
    const QJsonObject arguments{{"variablesReference", parentReference}, {"name", name}, {"value", value}};
    const auto revision = frameRevision_;
    client()->request("setVariable", arguments, context, [this, revision, handler](bool success, const QJsonObject& body, const QString& message) {
        if (revision == frameRevision_ && isPaused()) {
            // 設值也可能改變型別、子項目與監看式，重新取得同一框架的範圍。
            // Assignment can change the type, children and watch results. Refresh the same frame.
            if (success) {
                requestScopes();
            }
            handler(success, success ? body.value("value").toString() : adapterError(message));
        }
    });
}

void DebugSession::setExceptionFilters(const QStringList& filters) {
    exceptionFilters_ = filters;
    // 使用者在這次偵錯途中改了，就照使用者的 / The user changed them during this session, so theirs apply.
    launch_.exceptionFilters.reset();
    broadcast("setExceptionBreakpoints", exceptionArguments());
}

void DebugSession::sendStep(const QString& command) {
    if (!isPaused()) {
        return;
    }
    // debugpy 逐步執行後不一定送 continued，先自己切到執行中
    // debugpy does not always send continued after a step, so switch to running here.
    current_->stopped = false;
    setState(State::Running);
    clearFrames();
    client()->request(command, {{"threadId", currentThread_}}, this, {});
    nextStopTimer_->start();
}

void DebugSession::resume() {
    if (!isPaused()) {
        return;
    }
    // 「暫停」停住了每個程序，所以一起繼續；停在各自中斷點的程序則一次繼續一個
    // Pause stopped every process, so they resume together. Processes at their own breakpoints resume one at a time.
    for (DebugTarget* target : std::as_const(targets_)) {
        if (current_->byPause && target != current_ && target->stopped && target->byPause) {
            target->stopped = false;
            target->client->request("continue", {{"threadId", target->thread}}, this, {});
        }
    }
    sendStep("continue");
    nextStopTimer_->stop();
    showNextStopped();
}

void DebugSession::stepOver() {
    sendStep("next");
}

void DebugSession::stepInto() {
    sendStep("stepIn");
}

void DebugSession::stepOut() {
    sendStep("stepOut");
}

void DebugSession::pause() {
    if (state_ != State::Running) {
        return;
    }
    for (DebugTarget* target : std::as_const(targets_)) {
        if (target->initialized && !target->stopped) {
            target->client->request("pause", {{"threadId", target->thread}}, this, {});
        }
    }
}

void DebugSession::removeTemporaryBreakpointHit() {
    if (!std::exchange(current_->atBreakpoint, false) || frames_.isEmpty()) {
        return;
    }
    const DebugFrame& top = frames_.first();
    if (breakpoints_->contains(top.path, top.line) && breakpoints_->options(top.path, top.line).temporary) {
        breakpoints_->toggle(top.path, top.line);
    }
}

void DebugSession::requestStepInTargets(QObject* context, StepTargetsHandler handler) {
    if (!isPaused() || frameId() < 0) {
        handler({});
        return;
    }
    client()->request("stepInTargets", {{"frameId", frameId()}}, context,
                     [handler](bool success, const QJsonObject& body, const QString&) {
                         QList<StepTarget> targets;
                         for (const QJsonValue& value : success ? body.value("targets").toArray() : QJsonArray()) {
                             targets.append({value.toObject().value("id").toInt(), value.toObject().value("label").toString()});
                         }
                         handler(targets);
                     });
}

void DebugSession::stepIntoTarget(int targetId) {
    if (!isPaused()) {
        return;
    }
    current_->stopped = false;
    setState(State::Running);
    clearFrames();
    client()->request("stepIn", {{"threadId", currentThread_}, {"targetId", targetId}}, this, {});
    nextStopTimer_->start();
}

void DebugSession::forceRunToLine(const QString& path, int line) {
    if (!isPaused() || path.isEmpty()) {
        return;
    }
    // 先把其他中斷點都撤掉，只留這一行 / Withdraw every other breakpoint, keeping only this line.
    forceRun_ = true;
    sendAllBreakpoints();
    runToLine(path, line);
}

void DebugSession::runToLine(const QString& path, int line) {
    if (!isPaused() || path.isEmpty()) {
        return;
    }
    temporaryPath_ = path;
    temporaryLine_ = line;
    sendBreakpoints(path);
    resume();
}

void DebugSession::stop() {
    if (std::exchange(preparing_, false)) {
        // 轉接器還沒啟動：作廢背景準備，直接結束 / The adapter has not started: drop the preparation and end.
        ++startGeneration_;
        launch_.endpoint.clear();
        setState(State::Idle);
        emit finished(false);
        return;
    }
    DapClient* const program = targets_.first()->client;
    if (stopping_ || !isActive() || !program->isRunning()) {
        return;
    }
    stopping_ = true;
    clearFrames();
    drainLimit_->stop();
    drainTimer_->stop();
    nextStopTimer_->stop();
    // 依協定請轉接器結束程式；它沒反應就強制結束
    // Ask the adapter by the protocol to end the program; kill it if it does not respond.
    // 附加上去的程式不是我們啟動的，停止除錯時讓它繼續跑；遠端除錯的程式是我們啟動的，一起結束
    // An attached program was not started here, so it keeps running when debugging stops; a remote debug
    // session's program was, so it ends too.
    const QJsonObject arguments{{"terminateDebuggee", !launch_.isAttach() || launch_.remote.has_value()}};
    for (qsizetype i = targets_.size() - 1; i >= 0; --i) {
        targets_[i]->client->request("disconnect", arguments, this, {});
        targets_[i]->client->kill(kStopTimeoutMs);
    }
}

void DebugSession::onAdapterExited() {
    const bool failedToStart = launchFailed_ || (!targets_.first()->initialized && !stopping_);
    // 子程序的連線隨著 debugpy 的轉接器一起結束 / The children's connections end with debugpy's adapter.
    while (targets_.size() > 1) {
        targets_.takeLast()->deleteLater();
    }
    current_ = targets_.first();
    current_->reset();
    stopping_ = false;
    drainLimit_->stop();
    drainTimer_->stop();
    nextStopTimer_->stop();
    launch_.endpoint.clear();
    emit threadsChanged();
    temporaryPath_.clear();
    setState(State::Idle);
    clearFrames();
    emit scopesChanged({});
    emit finished(failedToStart);
}

}  // namespace je
