#include "ui/DebugSession.h"

#include "core/BreakpointStore.h"
#include "core/DapClient.h"
#include "core/JavaScriptDebug.h"
#include "core/LspTypes.h"
#include "core/RemoteJobs.h"

#include <QDir>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kStopTimeoutMs = 3000;
// terminated 之後等輸出安靜下來才中斷連線：這麼久沒有新輸出就算收完，最多等到上限
// After terminated, disconnect once the output goes quiet: this long without new output counts as
// drained, up to the cap.
constexpr int kDrainQuietMs = 500;
constexpr int kDrainLimitMs = 3000;
constexpr int kMaxFrames = 200;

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
    : QObject(parent), breakpoints_(breakpoints), client_(new DapClient(this)), drainLimit_(new QTimer(this)),
      drainTimer_(new QTimer(this)) {
    drainLimit_->setSingleShot(true);
    connect(drainLimit_, &QTimer::timeout, this, &DebugSession::stop);
    drainTimer_->setSingleShot(true);
    drainTimer_->setInterval(kDrainQuietMs);
    connect(drainTimer_, &QTimer::timeout, this, &DebugSession::stop);
    connect(client_, &DapClient::event, this, &DebugSession::onEvent);
    connect(client_, &DapClient::exited, this, &DebugSession::onAdapterExited);
    connect(client_, &DapClient::logMessage, this, [this](const QString& text) { emit output(text + u'\n', "console"); });
    connect(breakpoints_, &BreakpointStore::changed, this, [this](const QString& path) {
        if (initialized_) {
            sendBreakpoints(path);
        }
    });
    connect(breakpoints_, &BreakpointStore::mutedChanged, this, [this] {
        if (initialized_) {
            for (const QString& path : breakpoints_->paths()) {
                sendBreakpoints(path);
            }
        }
    });
}

DebugSession::~DebugSession() = default;

QString DebugSession::errorOutput() const {
    return client_->errorOutput();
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
        emit stateChanged(state);
    }
}

bool DebugSession::start(const DebugLaunch& launch) {
    if (isActive()) {
        return false;
    }
    launch_ = launch;
    initialized_ = false;
    launchFailed_ = false;
    forceRun_ = false;
    currentThread_ = 0;
    threads_.clear();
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
    if (isJavaScript()) {
        prepareNodeAdapter();
        return true;
    }
    if (launch_.remote) {
        prepareRemoteAdapter();
        return true;
    }
    return startAdapter({launch.python, "-m", "debugpy.adapter"});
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
    RemoteRequest request{host, RemoteRequest::Action::Debug, host.relativeFile(launch_.program), launch_.arguments};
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
        startAdapter(QStringList{result.command.program} + result.command.arguments);
    });
    watcher->setFuture(startRemoteRequest(std::move(request)));
}

void DebugSession::failStart(const QString& message) {
    launch_.endpoint.clear();
    emit output(message + u'\n', "stderr");
    setState(State::Idle);
    emit finished(true);
}

bool DebugSession::startAdapter(const QStringList& command) {
    if (!client_->start(command, launch_.workingDirectory, adapterEnvironment(launch_))) {
        launch_.endpoint.clear();
        setState(State::Idle);
        emit finished(true);
        return false;
    }
    const QJsonObject arguments{{"clientID", "jeditor-native"},    {"clientName", "JEditor Native"},
                                {"adapterID", isJavaScript() ? "javascript" : "python"}, {"pathFormat", "path"},
                                {"linesStartAt1", true},           {"columnsStartAt1", true},
                                {"supportsVariableType", true},    {"supportsRunInTerminalRequest", false}};
    client_->request("initialize", arguments, this, [this](bool success, const QJsonObject&, const QString& message) {
        if (!success && !stopping_) {
            launchFailed_ = true;
            emit output(tr("The debug adapter refused to start: %1\n").arg(adapterError(message)), "stderr");
            stop();
            return;
        }
        initialized_ = success;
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
        return remoteDebugAttachArguments(*launch_.remote);
    }
    if (launch_.isAttach()) {
        const QString host = launch_.attachHost.isEmpty() ? QStringLiteral("127.0.0.1") : launch_.attachHost;
        return {{"type", "python"},
                {"request", "attach"},
                {"name", "JEditor Native"},
                {"connect", QJsonObject{{"host", host}, {"port", launch_.attachPort}}},
                {"justMyCode", true},
                {"redirectOutput", true}};
    }
    QJsonObject arguments{{"type", "python"},
                          {"request", "launch"},
                          {"name", "JEditor Native"},
                          {"python", QJsonArray{launch_.python}},
                          {"args", QJsonArray::fromStringList(launch_.arguments)},
                          {"cwd", launch_.workingDirectory},
                          {"justMyCode", true},
                          {"console", "internalConsole"},
                          {"redirectOutput", true},
                          {"showReturnValue", true},
                          // 預設值會讓每個 Python 子程序停住，等另一個偵錯用戶端連上才執行；這裡不接子程序，所以要關掉，
                          // 否則用 multiprocessing 的程式永遠跑不完
                          // By default every Python child process stops until a second debug client attaches. None
                          // does here, so turn it off or a program using multiprocessing never finishes.
                          {"subProcess", false}};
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
    client_->request(command, launchArguments(), this, [this](bool success, const QJsonObject&, const QString& message) {
        if (!success && !stopping_) {
            launchFailed_ = true;
            emit output(tr("Could not launch: %1\n").arg(adapterError(message)), "stderr");
            stop();
        }
    });
    launch_.endpoint.clear();
}

void DebugSession::onEvent(const QString& name, const QJsonObject& body) {
    if (stopping_ && name != "output" && name != "exited") {
        return;
    }
    if (name == "initialized") {
        onInitializedEvent();
    } else if (name == "stopped") {
        onStopped(body);
    } else if (name == "continued") {
        clearFrames();
        setState(State::Running);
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
        // 程式最後的輸出可能在 terminated 之後才送到（走另一條管道）：等輸出安靜下來再中斷連線，
        // 否則最後幾行會不見
        // The program's last output can arrive after terminated, through another channel: wait for the
        // output to go quiet before disconnecting, or the final lines would be lost.
        if (!drainLimit_->isActive()) {
            drainLimit_->start(kDrainLimitMs);
            drainTimer_->start();
        }
    }
}

void DebugSession::onInitializedEvent() {
    for (const QString& path : breakpoints_->paths()) {
        sendBreakpoints(path);
    }
    // 像 PyCharm：預設未處理的例外會停下來 / As in PyCharm, an uncaught exception stops execution by default.
    client_->request("setExceptionBreakpoints", {{"filters", QJsonArray::fromStringList(exceptionFilters_)}}, this, {});
    client_->request("configurationDone", {}, this, {});
    setState(State::Running);
}

void DebugSession::sendBreakpoints(const QString& path) {
    if (isJavaScript() != isJavaScriptFile(path)) {
        return;
    }
    // 停用中斷點時送空清單，但跑到游標處的暫時中斷點照樣有效
    // Muted breakpoints are sent as an empty list; the run-to-cursor breakpoint still applies.
    QList<int> lines = breakpoints_->isMuted() || forceRun_ ? QList<int>() : breakpoints_->lines(path);
    lines.removeIf([this, &path](int line) { return !breakpoints_->options(path, line).enabled; });
    if (!temporaryPath_.isEmpty() && pathKey(temporaryPath_) == pathKey(path) && !lines.contains(temporaryLine_)) {
        lines.append(temporaryLine_);
    }
    QJsonArray breakpoints;
    for (const int line : lines) {
        QJsonObject breakpoint{{"line", line + 1}};
        const BreakpointOptions options = breakpoints_->options(path, line);
        if (!options.condition.isEmpty()) {
            breakpoint.insert("condition", options.condition);
        }
        if (!options.hitCondition.isEmpty()) {
            breakpoint.insert("hitCondition", options.hitCondition);
        }
        if (!options.logMessage.isEmpty()) {
            breakpoint.insert("logMessage", options.logMessage);
        }
        breakpoints.append(breakpoint);
    }
    const QJsonObject arguments{{"source", QJsonObject{{"path", QDir::toNativeSeparators(path)}}}, {"breakpoints", breakpoints}};
    client_->request("setBreakpoints", arguments, this, {});
}

void DebugSession::onStopped(const QJsonObject& body) {
    if (body.contains("threadId")) {
        currentThread_ = body.value("threadId").toInt();
    }
    if (!temporaryPath_.isEmpty()) {
        // 跑到游標處的暫時中斷點用一次就拿掉 / The run-to-cursor breakpoint is used once, then removed.
        const QString path = std::exchange(temporaryPath_, QString());
        sendBreakpoints(path);
    }
    if (std::exchange(forceRun_, false)) {
        // 強制跑到游標處時暫停了其他中斷點，停下來後送回去 / Force Run to Cursor held the others back; restore them.
        for (const QString& path : breakpoints_->paths()) {
            sendBreakpoints(path);
        }
    }
    stoppedAtBreakpoint_ = body.value("reason").toString() == QStringLiteral("breakpoint");
    setState(State::Paused);
    requestThreads();
    requestStackTrace();
}

void DebugSession::requestThreads() {
    client_->request("threads", {}, this, [this](bool success, const QJsonObject& body, const QString&) {
        if (!success || !isPaused()) {
            return;
        }
        threads_.clear();
        for (const QJsonValue& value : body.value("threads").toArray()) {
            const QJsonObject thread = value.toObject();
            threads_.append({thread.value("id").toInt(), thread.value("name").toString()});
        }
        emit threadsChanged();
    });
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
    client_->request("stackTrace", arguments, this, [this, revision](bool success, const QJsonObject& body, const QString&) {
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

void DebugSession::selectThread(int threadId) {
    if (!isPaused() || threadId == currentThread_) {
        return;
    }
    currentThread_ = threadId;
    requestStackTrace();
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
    client_->request("scopes", {{"frameId", frameId()}}, this, receive);
}

void DebugSession::fetchVariables(int reference, QObject* context, VariablesHandler handler) {
    if (!isPaused() || reference <= 0) {
        return;
    }
    client_->request("variables", {{"variablesReference", reference}}, context,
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
    client_->request("jeditor/typeSource", {{"variablesReference", reference}}, context,
                     [handler](bool success, const QJsonObject& body, const QString&) {
                         handler(success ? frameFrom(body) : DebugFrame{});
                     });
}

void DebugSession::evaluate(const QString& expression, QObject* context, EvaluateHandler handler) {
    if (!isActive() || !initialized_) {
        handler(false, tr("No debug session"));
        return;
    }
    QJsonObject arguments{{"expression", expression}, {"context", "repl"}};
    if (isPaused() && frameId() >= 0) {
        arguments.insert("frameId", frameId());
    }
    client_->request("evaluate", arguments, context, [this, handler](bool success, const QJsonObject& body, const QString& message) {
        handler(success, success ? body.value("result").toString() : adapterError(message));
    });
}

void DebugSession::evaluateWatch(const QString& expression, QObject* context, EvaluateHandler handler) {
    if (!isPaused() || frameId() < 0) {
        handler(false, tr("Not available while running"));
        return;
    }
    const QJsonObject arguments{{"expression", expression}, {"context", "watch"}, {"frameId", frameId()}};
    client_->request("evaluate", arguments, context, [this, handler](bool success, const QJsonObject& body, const QString& message) {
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
    client_->request("setVariable", arguments, context, [this, revision, handler](bool success, const QJsonObject& body, const QString& message) {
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
    if (initialized_) {
        client_->request("setExceptionBreakpoints", {{"filters", QJsonArray::fromStringList(filters)}}, this, {});
    }
}

void DebugSession::sendStep(const QString& command) {
    if (!isPaused()) {
        return;
    }
    // debugpy 逐步執行後不一定送 continued，先自己切到執行中
    // debugpy does not always send continued after a step, so switch to running here.
    setState(State::Running);
    clearFrames();
    client_->request(command, {{"threadId", currentThread_}}, this, {});
}

void DebugSession::resume() {
    sendStep("continue");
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
    if (state_ == State::Running) {
        client_->request("pause", {{"threadId", currentThread_}}, this, {});
    }
}

void DebugSession::removeTemporaryBreakpointHit() {
    if (!std::exchange(stoppedAtBreakpoint_, false) || frames_.isEmpty()) {
        return;
    }
    const DebugFrame& top = frames_.first();
    if (breakpoints_->contains(top.path, top.line) && breakpoints_->options(top.path, top.line).temporary) {
        breakpoints_->toggle(top.path, top.line);
        sendBreakpoints(top.path);
    }
}

void DebugSession::requestStepInTargets(QObject* context, StepTargetsHandler handler) {
    if (!isPaused() || frameId() < 0) {
        handler({});
        return;
    }
    client_->request("stepInTargets", {{"frameId", frameId()}}, context,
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
    setState(State::Running);
    clearFrames();
    client_->request("stepIn", {{"threadId", currentThread_}, {"targetId", targetId}}, this, {});
}

void DebugSession::forceRunToLine(const QString& path, int line) {
    if (!isPaused() || path.isEmpty()) {
        return;
    }
    // 先把其他中斷點都撤掉，只留這一行 / Withdraw every other breakpoint, keeping only this line.
    forceRun_ = true;
    for (const QString& other : breakpoints_->paths()) {
        sendBreakpoints(other);
    }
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
    if (stopping_ || !isActive() || !client_->isRunning()) {
        return;
    }
    stopping_ = true;
    clearFrames();
    drainLimit_->stop();
    drainTimer_->stop();
    // 依協定請轉接器結束程式；它沒反應就強制結束
    // Ask the adapter by the protocol to end the program; kill it if it does not respond.
    // 附加上去的程式不是我們啟動的，停止除錯時讓它繼續跑；遠端除錯的程式是我們啟動的，一起結束
    // An attached program was not started here, so it keeps running when debugging stops; a remote debug
    // session's program was, so it ends too.
    client_->request("disconnect", {{"terminateDebuggee", !launch_.isAttach() || launch_.remote.has_value()}}, this, {});
    client_->kill(kStopTimeoutMs);
}

void DebugSession::onAdapterExited() {
    const bool failedToStart = launchFailed_ || (!initialized_ && !stopping_);
    stopping_ = false;
    drainLimit_->stop();
    drainTimer_->stop();
    initialized_ = false;
    launch_.endpoint.clear();
    threads_.clear();
    emit threadsChanged();
    temporaryPath_.clear();
    setState(State::Idle);
    clearFrames();
    emit scopesChanged({});
    emit finished(failedToStart);
}

}  // namespace je
