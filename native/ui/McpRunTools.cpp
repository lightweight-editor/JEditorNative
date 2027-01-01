#include "ui/McpRunTools.h"

#include "core/BreakpointStore.h"
#include "core/McpProtocol.h"
#include "core/Once.h"
#include "core/PytestResults.h"
#include "ui/RunJobs.h"
#include "ui/SharedDebug.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QTimer>

#include <algorithm>

namespace je {

namespace {

constexpr int kDefaultFailures = 20;
constexpr int kMaxFailures = 200;
constexpr int kMillisecondsPerSecond = 1000;
constexpr int kDefaultStepSeconds = 10;
constexpr int kEvaluateMs = 40000;
constexpr char kNotPaused[] = "The program is not stopped. Pause it with debug_control, or wait with get_debug_state.";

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

int mcpWaitMilliseconds(const QJsonObject& arguments, int fallback) {
    return std::clamp(arguments.value("wait_seconds").toInt(fallback), 0, kMaxMcpWaitSeconds) * kMillisecondsPerSecond;
}

QString describeMcpTests(const TestSession& session, const QJsonObject& arguments) {
    const int limit = std::clamp(arguments.value("limit").toInt(kDefaultFailures), 1, kMaxFailures);
    QString text = QStringLiteral("Run %1, \"%2\": ").arg(session.id).arg(session.title);
    if (session.state != TestSession::State::Finished) {
        return text + (session.state == TestSession::State::Preparing ? QStringLiteral("still being prepared.") : QStringLiteral("still running."))
               + QStringLiteral(" Ask again with wait_seconds.");
    }
    text += QStringLiteral("finished. ") + session.summary;
    if (const QString failures = failuresText(session.cases, limit); !failures.isEmpty()) {
        text += QStringLiteral("\n\n") + failures;
    }
    if (!session.output.isEmpty()) {
        text += QStringLiteral("\n\nThe end of the output:\n") + session.output;
    }
    return text;
}

std::optional<RunConfig> McpRunProject::select(Task task, const QJsonObject& arguments, QString& error) const {
    if (root.isEmpty()) {
        error = QStringLiteral("No project is open.");
        return {};
    }
    const bool tests = task == Task::Tests;
    const QString wanted = arguments.value("configuration").toString();
    if (!wanted.isEmpty()) {
        QStringList names;
        for (const RunConfig& item : configs) {
            if (tests ? isTestKind(item.kind) : item.kind != RunConfig::Kind::Shell) {
                if (item.name == wanted) {
                    return item;
                }
                names.append(item.name);
            }
        }
        error = (tests ? QStringLiteral("There is no such test configuration. ") : QStringLiteral("There is no such Python configuration. "))
                + (names.isEmpty() ? QStringLiteral("The user has saved none.") : QStringLiteral("These exist: ") + names.join(QStringLiteral(", ")));
        return {};
    }
    const QString target = arguments.value("target").toString();
    const qsizetype node = target.indexOf(QStringLiteral("::"));
    const QString file = node < 0 ? target : target.left(node);
    const bool whole = tests && node < 0 && (file.isEmpty() || QDir::cleanPath(file) == u'.');
    const QString path = whole ? root : resolve(file);
    const QFileInfo info(path);
    if (tests && (path.isEmpty() || !(info.isFile() || (node < 0 && info.isDir())))) {
        error = QStringLiteral("The target is outside the project or does not exist.");
        return {};
    }
    if (!tests && (!path.endsWith(QStringLiteral(".py"), Qt::CaseInsensitive) || !info.isFile())) {
        error = QStringLiteral("The target must be a Python file in the project, or a test in one.");
        return {};
    }
    RunConfig config = tests || node >= 0 ? testConfig(node < 0 ? path : path + target.mid(node)) : configForFile(path);
    if (!tests) {
        config.parameters = arguments.value("parameters").toString();
    }
    return config;
}

bool McpDebugTools::answer(const QString& name, const QJsonObject& arguments, const Reply& reply) const {
    if (name == QLatin1String("start_debugging")) {
        start(arguments, reply);
    } else if (name == QLatin1String("get_debug_state")) {
        state(arguments.value("frame").toInt(-1), mcpWaitMilliseconds(arguments), reply);
    } else if (name == QLatin1String("debug_control")) {
        control(arguments, reply);
    } else if (name == QLatin1String("evaluate")) {
        evaluate(arguments, reply);
    } else if (name == QLatin1String("list_breakpoints")) {
        reply(mcpTextResult(describeBreakpoints(*breakpoints, project.root)));
    } else if (name == QLatin1String("set_breakpoint") || name == QLatin1String("remove_breakpoint")) {
        changeBreakpoint(arguments, name == QLatin1String("remove_breakpoint"), reply);
    } else {
        return false;
    }
    return true;
}

void McpDebugTools::state(int frame, int wait, const Reply& reply, const QString& note) const {
    shared->wait(wait, shared, [debug = shared, root = project.root, frame, reply, note] {
        debug->describe(frame, root, debug, [reply, note](const QString& text) { reply(mcpTextResult(text + note)); });
    });
}

void McpDebugTools::start(const QJsonObject& arguments, const Reply& reply) const {
    if (shared->isActive()) {
        reply(mcpTextResult(QStringLiteral("A debug session is already open. See get_debug_state."), true));
        return;
    }
    QString error;
    const auto config = project.select(McpRunProject::Task::Debug, arguments, error);
    if (!config) {
        reply(mcpTextResult(error, true));
        return;
    }
    // 測試框架會接住例外，所以也停在離開使用者程式碼的例外 / A test framework catches exceptions, so also stop where one leaves the user's code.
    QStringList filters{QStringLiteral("uncaught")};
    if (arguments.value("stop_on").toString() == QLatin1String("raised")) {
        filters.prepend(QStringLiteral("raised"));
    } else if (isTestKind(config->kind)) {
        filters = failureFilters();
    }
    shared->begin();
    const QString note = launch(*config, filters);
    state(-1, mcpWaitMilliseconds(arguments, kDefaultStepSeconds), reply, note);
}

void McpDebugTools::control(const QJsonObject& arguments, const Reply& reply) const {
    if (const QString refusal = shared->refusal(); !refusal.isEmpty()) {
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
        if (!session->isActive() && cancelPreparation) {
            cancelPreparation();
        } else {
            session->stop();
        }
    } else if (action == QLatin1String("pause")) {
        session->pause();
    } else if (step == nullptr) {
        reply(mcpTextResult(QStringLiteral("Unknown action."), true));
        return;
    } else if (!session->isPaused()) {
        reply(mcpTextResult(QString::fromLatin1(kNotPaused), true));
        return;
    } else {
        (session->*step)();
    }
    state(-1, mcpWaitMilliseconds(arguments, kDefaultStepSeconds), reply);
}

void McpDebugTools::evaluate(const QJsonObject& arguments, const Reply& reply) const {
    QString refusal = shared->refusal();
    if (refusal.isEmpty() && !session->isPaused()) {
        refusal = QString::fromLatin1(kNotPaused);
    }
    if (!refusal.isEmpty()) {
        reply(mcpTextResult(refusal, true));
        return;
    }
    const QString expression = arguments.value("expression").toString();
    const int frame = arguments.value("frame").toInt(shared->topFrame());
    const auto settle = once<const QString&, bool>([reply](const QString& text, bool error) { reply(mcpTextResult(text, error)); });
    session->evaluate(expression, shared, [show = evaluated, expression, settle](bool ok, const QString& result) {
        if (show) {
            show(expression, ok, result);
        }
        settle(result, !ok);
    }, frame);
    QTimer::singleShot(kEvaluateMs, shared, [settle] { settle(QStringLiteral("The expression has not finished yet."), true); });
}

void McpDebugTools::changeBreakpoint(const QJsonObject& arguments, bool remove, const Reply& reply) const {
    const QString path = project.resolve(arguments.value("path").toString());
    const int line = arguments.value("line").toInt() - 1;
    if (path.isEmpty() || line < 0 || !QFileInfo(path).isFile()) {
        reply(mcpTextResult(QStringLiteral("The path is outside the project or does not exist, or the line is missing."), true));
        return;
    }
    if (shared->isActive() && !shared->clientControls()) {
        reply(mcpTextResult(shared->refusal(), true));
        return;
    }
    if (breakpoints->contains(path, line) == remove) {
        breakpoints->toggle(path, line);
    }
    if (!remove && (arguments.contains("condition") || arguments.contains("log_message"))) {
        BreakpointOptions options;
        options.condition = arguments.value("condition").toString();
        options.logMessage = arguments.value("log_message").toString();
        breakpoints->setOptions(path, line, options);
    }
    reply(mcpTextResult(describeBreakpoints(*breakpoints, project.root)));
}

}  // namespace je
