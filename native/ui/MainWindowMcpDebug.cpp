// MainWindow 的 MCP 偵錯工具，用的就是偵錯視窗的工作階段：人看得到每一步，隨時可以接手。
// The MCP debugging tools of MainWindow, on the very session of the Debug window: the user sees every step and can take over at any time.
#include "ui/MainWindow.h"

#include "core/BreakpointStore.h"
#include "core/FrameworkRun.h"
#include "core/McpProtocol.h"
#include "core/Once.h"
#include "ui/DebugPanel.h"
#include "ui/SharedDebug.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonObject>
#include <QStatusBar>
#include <QTimer>

#include <algorithm>
#include <optional>

namespace je {

namespace {

constexpr int kStatusMs = 5000;
constexpr int kMillisecondsPerSecond = 1000;
constexpr int kDefaultStepSeconds = 10;
constexpr int kEvaluateMs = 40000;
constexpr char kNotPaused[] = "The program is not stopped. Pause it with debug_control, or wait with get_debug_state.";

int waitMilliseconds(const QJsonObject& arguments, int fallback) {
    return std::clamp(arguments.value("wait_seconds").toInt(fallback), 0, kMaxMcpWaitSeconds) * kMillisecondsPerSecond;
}

QString describeBreakpoints(const BreakpointStore& store, const QString& root) {
    QStringList lines;
    for (const QString& path : store.paths()) {
        for (const int line : store.lines(path)) {
            const BreakpointOptions options = store.options(path, line);
            lines.append(QStringLiteral("%1:%2").arg(QDir(root).relativeFilePath(path)).arg(line + 1)
                         + (options.condition.isEmpty() ? QString() : QStringLiteral("  if ") + options.condition)
                         + (options.logMessage.isEmpty() ? QString() : QStringLiteral("  logs ") + options.logMessage)
                         + (options.enabled ? QString() : QStringLiteral("  (disabled)")));
        }
    }
    const QString text = lines.isEmpty() ? QStringLiteral("There are no breakpoints.") : lines.join(u'\n');
    return store.isMuted() ? text + QStringLiteral("\nThe user has muted all breakpoints, so none of them stops the program.") : text;
}

}  // namespace

bool MainWindow::answerMcpDebug(const QString& name, const QJsonObject& arguments, const McpReply& reply) {
    if (name == QLatin1String("start_debugging")) {
        startMcpDebugging(arguments, reply);
    } else if (name == QLatin1String("get_debug_state")) {
        sharedDebug_->wait(waitMilliseconds(arguments, 0), this, [this, frame = arguments.value("frame").toInt(-1), reply] { replyDebugState(frame, reply); });
    } else if (name == QLatin1String("debug_control")) {
        controlMcpDebugging(arguments, reply);
    } else if (name == QLatin1String("evaluate")) {
        evaluateForMcp(arguments, reply);
    } else if (name == QLatin1String("list_breakpoints")) {
        reply(mcpTextResult(describeBreakpoints(*breakpoints_, projectRoot_)));
    } else if (name == QLatin1String("set_breakpoint") || name == QLatin1String("remove_breakpoint")) {
        changeMcpBreakpoint(arguments, name == QLatin1String("remove_breakpoint"), reply);
    } else {
        return false;
    }
    return true;
}

void MainWindow::replyDebugState(int frame, const McpReply& reply) {
    sharedDebug_->describe(frame, projectRoot_, this, [reply](const QString& text) { reply(mcpTextResult(text)); });
}

void MainWindow::startMcpDebugging(const QJsonObject& arguments, const McpReply& reply) {
    const auto fail = [reply](const QString& text) { reply(mcpTextResult(text, true)); };
    if (projectRoot_.isEmpty()) {
        fail(QStringLiteral("No project is open."));
        return;
    }
    if (sharedDebug_->isActive()) {
        fail(QStringLiteral("A debug session is already open. See get_debug_state."));
        return;
    }
    const QString wanted = arguments.value("configuration").toString();
    const QString target = arguments.value("target").toString();
    RunConfig config;
    if (!wanted.isEmpty()) {
        const auto found = std::find_if(runConfigs_.cbegin(), runConfigs_.cend(), [&](const RunConfig& each) { return each.name == wanted; });
        if (found == runConfigs_.cend() || found->kind == RunConfig::Kind::Shell) {
            QStringList names;
            for (const RunConfig& each : std::as_const(runConfigs_)) {
                names.append(each.name);
            }
            fail(QStringLiteral("There is no such Python configuration. ")
                 + (names.isEmpty() ? QStringLiteral("The user has saved none.") : QStringLiteral("These exist: ") + names.join(QStringLiteral(", "))));
            return;
        }
        config = *found;
    } else {
        const qsizetype names = target.indexOf(QStringLiteral("::"));
        const QString path = mcpProjectPath(names < 0 ? target : target.left(names));
        if (!path.endsWith(QStringLiteral(".py"), Qt::CaseInsensitive) || !QFileInfo(path).isFile()) {
            fail(QStringLiteral("The target must be a Python file in the project, or a test in one."));
            return;
        }
        config = names < 0 ? configForFile(path) : testConfig(path + target.mid(names));
        config.parameters = arguments.value("parameters").toString();
    }
    // 測試框架會接住例外，所以也停在離開使用者程式碼的例外 / A test framework catches exceptions, so also stop where one leaves the user's code.
    const QStringList filters = arguments.value("stop_on").toString() == QLatin1String("raised") ? QStringList{QStringLiteral("raised"), QStringLiteral("uncaught")}
                                                                                                 : QStringList{QStringLiteral("userUnhandled"), QStringLiteral("uncaught")};
    sharedDebug_->begin();
    statusBar()->showMessage(tr("An AI client started debugging: %1").arg(config.name), kStatusMs);
    prepareCommand(configForDebugger(config), [this, config, filters](const RunCommand& command) {
        if (debugSession_->isActive()) {
            sharedDebug_->abandon(QStringLiteral("The user started another session."));
            return;
        }
        DebugLaunch launch = debugLaunch(config, command);
        launch.exceptionFilters = filters;
        startDebugging(launch, true);
    }, RunPlace::Project, [this](const QString& reason) { sharedDebug_->abandon(reason); });
    const QString note = unsavedNote();
    sharedDebug_->wait(waitMilliseconds(arguments, kDefaultStepSeconds), this, [this, reply, note] {
        sharedDebug_->describe(-1, projectRoot_, this, [reply, note](const QString& text) { reply(mcpTextResult(text + note)); });
    });
}

void MainWindow::controlMcpDebugging(const QJsonObject& arguments, const McpReply& reply) {
    if (const QString refusal = sharedDebug_->refusal(); !refusal.isEmpty()) {
        reply(mcpTextResult(refusal, true));
        return;
    }
    const QString action = arguments.value("action").toString();
    static const QHash<QString, void (DebugSession::*)()> steps{{QStringLiteral("continue"), &DebugSession::resume},
                                                                {QStringLiteral("step_over"), &DebugSession::stepOver},
                                                                {QStringLiteral("step_into"), &DebugSession::stepInto},
                                                                {QStringLiteral("step_out"), &DebugSession::stepOut}};
    const auto step = steps.value(action, nullptr);
    if (action == QLatin1String("stop")) {
        debugSession_->stop();
    } else if (action == QLatin1String("pause")) {
        debugSession_->pause();
    } else if (step == nullptr) {
        reply(mcpTextResult(QStringLiteral("Unknown action."), true));
        return;
    } else if (!debugSession_->isPaused()) {
        reply(mcpTextResult(QString::fromLatin1(kNotPaused), true));
        return;
    } else {
        (debugSession_->*step)();
    }
    sharedDebug_->wait(waitMilliseconds(arguments, kDefaultStepSeconds), this, [this, reply] { replyDebugState(-1, reply); });
}

void MainWindow::evaluateForMcp(const QJsonObject& arguments, const McpReply& reply) {
    QString refusal = sharedDebug_->refusal();
    if (refusal.isEmpty() && !debugSession_->isPaused()) {
        refusal = QString::fromLatin1(kNotPaused);
    }
    if (!refusal.isEmpty()) {
        reply(mcpTextResult(refusal, true));
        return;
    }
    const QString expression = arguments.value("expression").toString();
    const int frame = arguments.value("frame").toInt(sharedDebug_->topFrame());
    const auto settle = once<const QString&, bool>([reply](const QString& text, bool error) { reply(mcpTextResult(text, error)); });
    debugSession_->evaluate(expression, this, [this, expression, settle](bool ok, const QString& result) {
        // 使用者在主控台看得到代理算了什麼 / The user sees in the console what the client evaluated.
        debugPanel_->showEvaluation(tr("AI client: %1").arg(expression), ok, result);
        settle(result, !ok);
    }, frame);
    QTimer::singleShot(kEvaluateMs, this, [settle] { settle(QStringLiteral("The expression has not finished yet."), true); });
}

void MainWindow::changeMcpBreakpoint(const QJsonObject& arguments, bool remove, const McpReply& reply) {
    const QString path = mcpProjectPath(arguments.value("path").toString());
    const int line = arguments.value("line").toInt() - 1;
    if (path.isEmpty() || line < 0 || !QFileInfo(path).isFile()) {
        reply(mcpTextResult(QStringLiteral("The path is outside the project or does not exist, or the line is missing."), true));
        return;
    }
    if (sharedDebug_->isActive() && !sharedDebug_->clientControls()) {
        reply(mcpTextResult(sharedDebug_->refusal(), true));
        return;
    }
    if (breakpoints_->contains(path, line) == remove) {
        breakpoints_->toggle(path, line);
    }
    if (!remove && (arguments.contains("condition") || arguments.contains("log_message"))) {
        BreakpointOptions options;
        options.condition = arguments.value("condition").toString();
        options.logMessage = arguments.value("log_message").toString();
        breakpoints_->setOptions(path, line, options);
    }
    reply(mcpTextResult(describeBreakpoints(*breakpoints_, projectRoot_)));
}

}  // namespace je
