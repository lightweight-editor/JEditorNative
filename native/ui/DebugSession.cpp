#include "ui/DebugSession.h"

#include "core/BreakpointStore.h"
#include "core/DapClient.h"
#include "core/LspTypes.h"

#include <QDir>
#include <QJsonArray>
#include <QTimer>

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
    forceRun_ = false;
    currentThread_ = 0;
    threads_.clear();
    frames_.clear();
    currentFrame_ = -1;
    temporaryPath_.clear();
    QProcessEnvironment environment = launch.environment.isEmpty() ? QProcessEnvironment::systemEnvironment() : launch.environment;
    // 即時、UTF-8 的輸出；關掉 pydevd 對凍結模組的警告，它在 3.11 起每次都會出現
    // Unbuffered UTF-8 output, and pydevd's frozen-modules warning (shown every time from 3.11) turned off.
    environment.insert("PYTHONUNBUFFERED", "1");
    environment.insert("PYTHONIOENCODING", "utf-8");
    environment.insert("PYDEVD_DISABLE_FILE_VALIDATION", "1");
    setState(State::Starting);
    if (!client_->start({launch.python, "-m", "debugpy.adapter"}, launch.workingDirectory, environment)) {
        setState(State::Idle);
        emit finished(true);
        return false;
    }
    const QJsonObject arguments{{"clientID", "jeditor-native"},    {"clientName", "JEditor Native"},
                                {"adapterID", "python"},           {"pathFormat", "path"},
                                {"linesStartAt1", true},           {"columnsStartAt1", true},
                                {"supportsVariableType", true},    {"supportsRunInTerminalRequest", false}};
    client_->request("initialize", arguments, this, [this](bool success, const QJsonObject&, const QString& message) {
        if (!success) {
            emit output(tr("The debug adapter refused to start: %1\n").arg(message), "stderr");
            stop();
            return;
        }
        initialized_ = true;
        if (!stopping_) {
            sendLaunch();
        }
    });
    return true;
}

QJsonObject DebugSession::launchArguments() const {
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
                          {"showReturnValue", true}};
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
        if (!success) {
            emit output(tr("Could not launch: %1\n").arg(message), "stderr");
            stop();
        }
    });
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

void DebugSession::evaluate(const QString& expression, QObject* context, EvaluateHandler handler) {
    if (!isActive() || !initialized_) {
        handler(false, tr("No debug session"));
        return;
    }
    QJsonObject arguments{{"expression", expression}, {"context", "repl"}};
    if (isPaused() && frameId() >= 0) {
        arguments.insert("frameId", frameId());
    }
    client_->request("evaluate", arguments, context, [handler](bool success, const QJsonObject& body, const QString& message) {
        handler(success, success ? body.value("result").toString() : message);
    });
}

void DebugSession::evaluateWatch(const QString& expression, QObject* context, EvaluateHandler handler) {
    if (!isPaused() || frameId() < 0) {
        handler(false, tr("Not available while running"));
        return;
    }
    const QJsonObject arguments{{"expression", expression}, {"context", "watch"}, {"frameId", frameId()}};
    client_->request("evaluate", arguments, context, [handler](bool success, const QJsonObject& body, const QString& message) {
        handler(success, success ? body.value("result").toString() : message);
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
            handler(success, success ? body.value("value").toString() : message);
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
    if (stopping_ || !isActive() || !client_->isRunning()) {
        return;
    }
    stopping_ = true;
    clearFrames();
    drainLimit_->stop();
    drainTimer_->stop();
    // 依協定請轉接器結束程式；它沒反應就強制結束
    // Ask the adapter by the protocol to end the program; kill it if it does not respond.
    // 附加上去的程式不是我們啟動的，停止除錯時讓它繼續跑
    // An attached program was not started here, so it keeps running when debugging stops.
    client_->request("disconnect", {{"terminateDebuggee", !launch_.isAttach()}}, this, {});
    client_->kill(kStopTimeoutMs);
}

void DebugSession::onAdapterExited() {
    stopping_ = false;
    drainLimit_->stop();
    drainTimer_->stop();
    const bool failedToStart = !initialized_;
    initialized_ = false;
    threads_.clear();
    emit threadsChanged();
    temporaryPath_.clear();
    setState(State::Idle);
    clearFrames();
    emit scopesChanged({});
    emit finished(failedToStart);
}

}  // namespace je
