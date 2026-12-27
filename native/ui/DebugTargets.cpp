// DebugSession 的多程序部分：連上程式啟動的子程序、在停住的程序之間切換，並把中斷點送給每一個。
// DebugSession's side for several processes: attach to the children a program starts, move between stopped processes and
// send the breakpoints to each.
#include "core/BreakpointStore.h"
#include "core/DebugBridge.h"
#include "core/JavaScriptDebug.h"
#include "core/LspTypes.h"
#include "ui/DebugTarget.h"

#include <QDir>
#include <QJsonArray>
#include <QTimer>

#include <algorithm>

namespace je {

namespace {

constexpr int kChildCloseMs = 1000;

void addCondition(QJsonObject& breakpoint, const BreakpointOptions& options) {
    if (!options.condition.isEmpty()) {
        breakpoint.insert("condition", options.condition);
    }
    if (!options.hitCondition.isEmpty()) {
        breakpoint.insert("hitCondition", options.hitCondition);
    }
}

}  // namespace

QJsonObject initializeArguments(bool javaScript) {
    return {{"clientID", "jeditor-native"},
            {"clientName", "JEditor Native"},
            {"adapterID", javaScript ? "javascript" : "python"},
            {"pathFormat", "path"},
            {"linesStartAt1", true},
            {"columnsStartAt1", true},
            {"supportsVariableType", true},
            {"supportsRunInTerminalRequest", false}};
}

DapClient* DebugSession::client() const {
    return current_->client;
}

qint64 DebugSession::currentProcess() const {
    return current_->process;
}

DebugTarget* DebugSession::addTarget(qint64 process) {
    auto* target = new DebugTarget(process, this);
    targets_.append(target);
    connect(target->client, &DapClient::event, this,
            [this, target](const QString& name, const QJsonObject& body) { onEvent(target, name, body); });
    connect(target->client, &DapClient::exited, this,
            [this, target] { target->process == 0 ? onAdapterExited() : onTerminated(target); });
    connect(target->client, &DapClient::logMessage, this,
            [this](const QString& text) { emit output(text + u'\n', "console"); });
    return target;
}

void DebugSession::attachChild(const QJsonObject& body) {
    const QJsonObject address = body.value("connect").toObject();
    const qint64 process = body.value("subProcessId").toInteger();
    if (process <= 0) {
        return;
    }
    if (!launch_.childProcesses) {
        releaseChild(body);
        return;
    }
    DebugTarget* target = addTarget(process);
    const QStringList command =
        debugBridgeCommand(launch_.python, address.value("host").toString(), address.value("port").toInt());
    if (!target->client->start(command, launch_.workingDirectory, adapterEnvironment(launch_))) {
        removeChild(target);
        return;
    }
    emit output(tr("Debugging child process %1\n").arg(process), "console");
    QJsonObject arguments = body;
    if (!launch_.isAttach()) {
        // 我們啟動的程式，子程序的輸出已經從同一條管道送來；再轉送一次就會印兩遍
        // A program started here already passes its children's output through the same pipe; redirecting it as well
        // would print it twice.
        arguments.insert("redirectOutput", false);
    }
    target->client->request("initialize", initializeArguments(false), target,
                            [this, target, arguments](bool success, const QJsonObject&, const QString&) {
                                if (!success || stopping_) {
                                    return;
                                }
                                target->initialized = true;
                                target->client->request("attach", arguments, target, {});
                            });
}

void DebugSession::releaseChild(const QJsonObject& body) {
    const QJsonObject address = body.value("connect").toObject();
    auto* child = new DapClient(this);
    connect(child, &DapClient::exited, child, &QObject::deleteLater);
    connect(child, &DapClient::event, this, [this, child](const QString& name, const QJsonObject& details) {
        if (name == "initialized") {
            child->request("configurationDone", {}, child, {});
        } else if (name == "debugpyAttach") {
            releaseChild(details);
        }
    });
    if (!child->start(debugBridgeCommand(launch_.python, address.value("host").toString(), address.value("port").toInt()),
                      launch_.workingDirectory, adapterEnvironment(launch_))) {
        child->deleteLater();
        return;
    }
    child->request("initialize", initializeArguments(false), child, [child, body](bool success, const QJsonObject&, const QString&) {
        if (!success) {
            child->kill();
            return;
        }
        child->request("attach", body, child, [child](bool, const QJsonObject&, const QString&) {
            child->request("disconnect", {{"terminateDebuggee", false}}, child, {});
            child->kill(kChildCloseMs);
        });
    });
}

void DebugSession::removeChild(DebugTarget* target) {
    if (!targets_.removeOne(target)) {
        return;
    }
    disconnect(target->client, nullptr, this, nullptr);
    if (target->client->isRunning()) {
        connect(target->client, &DapClient::exited, target, &QObject::deleteLater);
        target->client->request("disconnect", {{"terminateDebuggee", false}}, target, {});
        target->client->kill(kChildCloseMs);
    } else {
        target->deleteLater();
    }
    if (target == current_) {
        current_ = targets_.first();
        currentThread_ = current_->thread;
        clearFrames();
        setState(State::Running);
        showNextStopped();
    }
    emit threadsChanged();
}

void DebugSession::switchTo(DebugTarget* target) {
    nextStopTimer_->stop();
    current_ = target;
    currentThread_ = target->thread;
    setState(State::Paused);
    requestThreads(target);
    requestStackTrace();
}

void DebugSession::showNextStopped() {
    if (stopping_ || state_ != State::Running) {
        return;
    }
    const auto next = std::ranges::find_if(targets_, [](const DebugTarget* target) { return target->stopped; });
    if (next != targets_.end()) {
        switchTo(*next);
    }
}

QList<DebugThread> DebugSession::threads() const {
    QList<DebugThread> threads;
    for (const DebugTarget* target : targets_) {
        if (target->stopped) {
            threads += target->threads;
        }
    }
    return threads;
}

void DebugSession::requestThreads(DebugTarget* target) {
    target->client->request("threads", {}, target, [this, target](bool success, const QJsonObject& body, const QString&) {
        if (!success || !target->stopped || stopping_) {
            return;
        }
        target->threads.clear();
        for (const QJsonValue& value : body.value("threads").toArray()) {
            const QJsonObject thread = value.toObject();
            const QString name = thread.value("name").toString();
            target->threads.append({thread.value("id").toInt(),
                                    target->process == 0 ? name : tr("Process %1: %2").arg(target->process).arg(name),
                                    target->process});
        }
        emit threadsChanged();
    });
}

void DebugSession::selectThread(int threadId, qint64 process) {
    const auto target = std::ranges::find_if(targets_, [process](const DebugTarget* each) { return each->process == process; });
    if (!isPaused() || target == targets_.end() || !(*target)->stopped ||
        (*target == current_ && threadId == currentThread_)) {
        return;
    }
    current_ = *target;
    current_->thread = currentThread_ = threadId;
    requestStackTrace();
}

void DebugSession::broadcast(const QString& command, const QJsonObject& arguments) {
    for (const DebugTarget* target : std::as_const(targets_)) {
        if (target->initialized) {
            target->client->request(command, arguments, this, {});
        }
    }
}

QJsonObject DebugSession::breakpointArguments(const QString& path) const {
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
        addCondition(breakpoint, options);
        if (!options.logMessage.isEmpty()) {
            breakpoint.insert("logMessage", options.logMessage);
        }
        breakpoints.append(breakpoint);
    }
    return {{"source", QJsonObject{{"path", QDir::toNativeSeparators(path)}}}, {"breakpoints", breakpoints}};
}

QJsonObject DebugSession::functionBreakpointArguments() const {
    QJsonArray breakpoints;
    const QMap<QString, BreakpointOptions> functions =
        breakpoints_->isMuted() || forceRun_ ? QMap<QString, BreakpointOptions>() : breakpoints_->functions();
    for (auto it = functions.cbegin(); it != functions.cend(); ++it) {
        if (it->enabled) {
            QJsonObject breakpoint{{"name", it.key()}};
            addCondition(breakpoint, it.value());
            breakpoints.append(breakpoint);
        }
    }
    return {{"breakpoints", breakpoints}};
}

QJsonObject DebugSession::exceptionArguments() const {
    return {{"filters", QJsonArray::fromStringList(launch_.exceptionFilters.value_or(exceptionFilters_))}};
}

void DebugSession::sendBreakpoints(const QString& path) {
    if (isJavaScript() == isJavaScriptFile(path)) {
        broadcast("setBreakpoints", breakpointArguments(path));
    }
}

void DebugSession::sendAllBreakpoints() {
    for (const QString& path : breakpoints_->paths()) {
        sendBreakpoints(path);
    }
    if (!isJavaScript()) {
        broadcast("setFunctionBreakpoints", functionBreakpointArguments());
    }
}

void DebugSession::jumpToLine(const QString& path, int line, QObject* context, EvaluateHandler handler) {
    if (!isPaused() || isJavaScript() || path.isEmpty()) {
        handler(false, tr("Only a paused Python program can jump to another line."));
        return;
    }
    const QJsonObject place{{"source", QJsonObject{{"path", QDir::toNativeSeparators(path)}}}, {"line", line + 1}};
    const auto revision = frameRevision_;
    client()->request("gotoTargets", place, context,
                      [this, context, revision, handler](bool success, const QJsonObject& body, const QString& message) {
        const QJsonArray found = body.value("targets").toArray();
        if (revision != frameRevision_ || !isPaused()) {
            handler(false, tr("The selected frame changed. Choose a line at the current stop."));
            return;
        }
        const auto id = found.isEmpty() ? QJsonValue{} : found.first().toObject().value("id");
        if (!success || !id.isDouble()) {
            handler(false, message.trimmed().isEmpty() ? tr("Choose an executable line in the current function.") : message);
            return;
        }
        // 成功時轉接器會再送一次 stopped，畫面跟著更新 / On success the adapter sends stopped again, which updates
        // the view.
        const QJsonObject jump{{"threadId", currentThread_}, {"targetId", id}};
        client()->request("goto", jump, context, [handler](bool jumped, const QJsonObject&, const QString& reason) {
            if (!jumped && reason.trimmed().isEmpty()) {
                handler(false, tr("The debugger rejected the jump. Step to the next statement or choose another line."));
            } else {
                handler(jumped, reason);
            }
        });
    });
}

}  // namespace je
