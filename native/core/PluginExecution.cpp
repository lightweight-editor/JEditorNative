#include "core/PluginExecution.h"

#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "core/PluginFiles.h"
#include "core/ProjectLifecycle.h"
#include "core/Settings.h"

#include <QApplicationStatic>
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QThreadPool>

#include <algorithm>
#include <utility>

namespace je {
namespace {

using Outcome = PluginResult::Outcome;

enum class PipeMode { Plugin, Ruff };

constexpr int kRuffTimeoutMs = 15000;
constexpr int kCancelPollMs = 50;
constexpr int kStartTimeoutMs = 10000;
constexpr int kStopTimeoutMs = 2000;
constexpr int kMaxLogBytes = 64 * 1024;
constexpr int kMaxUtf8EditBytes = kMaxPluginEditUnits * 3;
constexpr int kMaxTemplateName = 1024;
constexpr int kMaxTemplateVariable = 255;

QStringList pathExtensions() {
#ifdef Q_OS_WIN
    const auto value = qEnvironmentVariable("PATHEXT", QStringLiteral(".COM;.EXE;.BAT;.CMD"));
    return value.split(u';', Qt::SkipEmptyParts);
#else
    return {};
#endif
}

QString projectPython(const QSettings& settings, const PluginRequest& request) {
    const auto& root = request.context.projectRoot;
    if (!request.context.python.isEmpty()) {
        return request.context.python;
    }
    const auto key = projectKey(root, QLatin1StringView(settings_keys::kProjectInterpreter));
    const auto selected = settings.value(key).toString();
    const auto configured = selected.isEmpty() ? settings.value(settings_keys::kInterpreter).toString() : selected;
    if (!configured.isEmpty()) {
        return configured;
    }
    const auto found = findPythonInterpreter(root);
    return found.isEmpty() ? request.discoveredPython : found;
}

struct OutputBuffer {
    qsizetype capacity;
    QByteArray data = {};
    bool truncated = false;

    void append(const QByteArray& bytes) {
        const auto take = std::min(capacity - data.size(), bytes.size());
        data.append(bytes.constData(), take);
        truncated |= take != bytes.size();
    }

    QString log() const {
        const auto prefix = QString::fromUtf8(QByteArrayView(data).first(std::min<qsizetype>(kMaxLogBytes, data.size())));
        return truncated || data.size() > kMaxLogBytes ? prefix + u'…' : prefix;
    }
};

PluginResult completed(const PluginCommand& command, const QString& input, const QProcess& process,
                       const OutputBuffer& out, const OutputBuffer& errors, bool preserveEol) {
    const bool ok = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    if (!ok || command.output == CommandOutput::Log) {
        const auto exitCode = process.exitCode();
        const auto log = QStringLiteral("%1 (exit %2)\n%3%4").arg(command.title).arg(exitCode).arg(out.log(), errors.log());
        return {ok ? Outcome::Success : Outcome::Failed, command.title, log, {}, exitCode};
    }
    if (command.output == CommandOutput::Silent) {
        return {Outcome::Success, command.title};
    }
    auto text = QString::fromUtf8(out.data);
    if (out.truncated || text.size() > kMaxPluginEditUnits) {
        return {Outcome::TooLarge, command.title};
    }
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    if (preserveEol && !input.endsWith(u'\n') && text.endsWith(u'\n')) {
        text.chop(1);
    }
    return {Outcome::Success, command.title, text};
}

PluginResult pipe(const PluginCommand& command, const QString& input, const RunCommand& prepared,
                  const std::atomic_bool& cancel, PipeMode mode = PipeMode::Plugin) {
    const QDeadlineTimer deadline = mode == PipeMode::Ruff ? QDeadlineTimer(kRuffTimeoutMs)
                                                          : QDeadlineTimer(QDeadlineTimer::Forever);
    const bool edit = command.output == CommandOutput::ReplaceSelection || command.output == CommandOutput::ReplaceDocument;
    OutputBuffer output{edit ? kMaxUtf8EditBytes : kMaxLogBytes};
    OutputBuffer errors{kMaxLogBytes};
    QProcess process;
    process.setWorkingDirectory(prepared.workingDirectory);
    process.setProcessEnvironment(prepared.environment);
#ifdef Q_OS_WIN
    process.setNativeArguments(prepared.nativeArguments);
#endif
    const auto drainOutput = [&] { output.append(process.readAllStandardOutput()); };
    const auto drainErrors = [&] { errors.append(process.readAllStandardError()); };
    QObject::connect(&process, &QProcess::readyReadStandardOutput, &process, drainOutput);
    QObject::connect(&process, &QProcess::readyReadStandardError, &process, drainErrors);
    process.start(prepared.program, prepared.arguments);
    if (!process.waitForStarted(kStartTimeoutMs)) {
        return {Outcome::StartFailure, command.title, process.errorString()};
    }
    const auto bytes = input.toUtf8();
    const bool sent = bytes.isEmpty() || process.write(bytes) == bytes.size();
    process.closeWriteChannel();
    while (process.state() != QProcess::NotRunning) {
        if (cancel.load() || !sent || (edit && output.truncated) || deadline.hasExpired()) {
            process.kill();
            process.waitForFinished(kStopTimeoutMs);
            break;
        }
        process.waitForFinished(kCancelPollMs);
    }
    drainOutput();
    drainErrors();
    if (cancel.load()) {
        return {Outcome::Cancelled, command.title};
    }
    if (!sent) {
        return {Outcome::StartFailure, command.title, process.errorString()};
    }
    if (edit && output.truncated) {
        return {Outcome::TooLarge, command.title};
    }
    if (deadline.hasExpired()) {
        return {Outcome::Failed, command.title, QCoreApplication::translate("PluginExecution", "Formatter timed out.")};
    }
    if (edit && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 && !output.data.isValidUtf8()) {
        return {Outcome::Failed, command.title, QCoreApplication::translate("PluginExecution", "Invalid UTF-8 from formatter.")};
    }
    return completed(command, input, process, output, errors, mode == PipeMode::Plugin);
}

PluginResult prepare(const PluginCommand& command, const CommandContext& context, const PathExists& isFile) {
    auto expanded = expandPluginCommand(command, context);
    if (!expanded) {
        return {Outcome::TooLarge, command.title};
    }
    if (expanded->arguments.isEmpty() || expanded->arguments.first().isEmpty()) {
        return {Outcome::EmptyCommand, command.title};
    }
    const auto program = expanded->arguments.takeFirst();
    auto environment = activatedEnvironment(QProcessEnvironment::systemEnvironment(), context.projectRoot, isFile);
    for (const auto& [name, value] : std::as_const(expanded->environment)) {
        environment.insert(name, value);
    }
    const auto paths = environment.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
    const auto resolved = resolveCommandProgram(program, virtualEnvBinDirs(context.projectRoot), paths, pathExtensions(), isFile);
    if (resolved.isEmpty()) {
        return {Outcome::MissingProgram, command.title, program};
    }
    const auto plan = planLaunch(resolved, expanded->arguments, isFile);
    if (!plan.error.isEmpty()) {
        return {Outcome::UnsafeCommand, command.title, plan.error};
    }
    auto directory = expanded->directory;
    if (directory.isEmpty() || !QFileInfo(directory).isDir()) {
        directory = context.projectRoot.isEmpty() ? QFileInfo(context.file).absolutePath() : context.projectRoot;
    }
    const bool terminal = command.output == CommandOutput::Terminal && plan.nativeArguments.isEmpty();
    return {terminal ? Outcome::Terminal : Outcome::Run, command.title, {},
            {plan.program, plan.arguments, directory, environment, plan.nativeArguments}};
}

}  // namespace

namespace {

// 隨 QApplication 一起銷毀，不是在行程結束時：那時工作執行緒已被系統終止，解構會永遠等下去。
// Destroyed with QApplication rather than at process exit, when Windows has already ended the worker
// threads and the destructor would wait for them forever.
struct CommandPool final : QThreadPool {
    CommandPool() { setMaxThreadCount(2); }
};

Q_APPLICATION_STATIC(CommandPool, pluginCommandPoolInstance)

}  // namespace

QThreadPool* pluginCommandPool() {
    return pluginCommandPoolInstance();
}

PluginResult runRuffFormatter(const QString& root, const QString& file, const QString& text, const std::atomic_bool& cancel) {
    return runPythonFormatter(QStringLiteral("ruff"), root, file, text, cancel);
}

const QStringList& pythonFormatterTools() {
    static const QStringList tools{QStringLiteral("ruff"), QStringLiteral("black"), QStringLiteral("autopep8"),
                                   QStringLiteral("yapf")};
    return tools;
}

PluginResult runPythonFormatter(const QString& tool, const QString& root, const QString& file, const QString& text,
                                const std::atomic_bool& cancel) {
    const QString name = file.isEmpty() ? QStringLiteral("untitled.py") : file;
    // 每個工具從標準輸入讀程式碼；檔名讓它找到專案的設定（pyproject.toml 等）
    // Each tool reads the code on stdin; the file name lets it find the project's configuration (pyproject.toml…).
    QStringList arguments;
    if (tool == QLatin1String("ruff")) {
        arguments = {QStringLiteral("format"), QStringLiteral("--stdin-filename"), name, QStringLiteral("-")};
    } else if (tool == QLatin1String("black")) {
        arguments = {QStringLiteral("--quiet"), QStringLiteral("--stdin-filename"), name, QStringLiteral("-")};
    } else if (tool == QLatin1String("autopep8")) {
        arguments = {QStringLiteral("-")};
    } else if (tool == QLatin1String("yapf")) {
        arguments = {};
    }
    PluginCommand command;
    command.title = tool == QLatin1String("ruff") ? QStringLiteral("ruff format") : tool;
    command.output = CommandOutput::ReplaceDocument;
    if (!pythonFormatterTools().contains(tool)) {
        return {Outcome::MissingProgram, command.title};
    }
    if (text.size() > kMaxPluginEditUnits) {
        return {Outcome::TooLarge, command.title};
    }
    const QString program = findProgram(tool, virtualEnvBinDirs(root));
    if (cancel.load()) {
        return {Outcome::Cancelled, command.title};
    }
    if (program.isEmpty()) {
        return {Outcome::MissingProgram, command.title};
    }
    const RunCommand prepared{program, arguments, root, QProcessEnvironment::systemEnvironment(), {}};
    return pipe(command, text, prepared, cancel, PipeMode::Ruff);
}

PluginResources::~PluginResources() {
    if (!folders_.isEmpty()) {
        pluginFilePool()->start([folders = std::move(folders_)]() mutable { folders.clear(); });
    }
}

QString PluginResources::directory(const QString& root, const std::atomic_bool& cancel, QString* error) {
    if (!root.startsWith(QStringLiteral(":/"))) {
        return root;
    }
    // 內建檔案在同一視窗內只展開一次，Run 與 Terminal 接手後仍能取用。
    // Extract a built-in folder once per window and retain it for Run and Terminal.
    QMutexLocker lock(&mutex_);
    if (const auto it = folders_.constFind(root); it != folders_.cend()) {
        return it.value()->path();
    }
    auto folder = std::make_shared<QTemporaryDir>();
    if (!folder->isValid() || !copyPluginTree(root, folder->path(), cancel, error)) {
        return {};
    }
    folders_.insert(root, folder);
    return folder->path();
}

PluginResult executePlugin(const PluginRequest& request, PluginResources& resources, const std::atomic_bool& cancel) {
    const PathExists isFile = [&cancel](const QString& path) { return !cancel.load() && QFileInfo(path).isFile(); };
    auto context = request.context;
    for (const auto& candidate : request.candidates) {
        const auto& command = candidate.command;
        if (cancel.load()) {
            return {Outcome::Cancelled, command.title};
        }
        if (!commandApplies(command.when, context, isFile)) {
            continue;
        }
        if (request.input.size() > kMaxPluginEditUnits || context.selection.size() > kMaxPluginEditUnits) {
            return {Outcome::TooLarge, command.title};
        }
        QString error;
        context.pluginDir = resources.directory(candidate.directory, cancel, &error);
        if (context.pluginDir.isEmpty() && !candidate.directory.isEmpty()) {
            return {cancel.load() ? Outcome::Cancelled : Outcome::StartFailure, command.title, error};
        }
        const auto settings = openSettings();
        context.python = projectPython(*settings, request);
        for (const auto& setting : candidate.settings) {
            const auto key = QStringLiteral("plugins/%1/%2").arg(command.pluginId, setting.key);
            context.settings.insert(setting.key, settings->value(key, setting.defaultValue).toString());
        }
        auto result = prepare(command, context, isFile);
        if (cancel.load()) {
            return {Outcome::Cancelled, command.title};
        }
        if (result.outcome != Outcome::Run || command.output == CommandOutput::Run || command.output == CommandOutput::Terminal) {
            return result;
        }
        return pipe(command, request.input, result.launch, cancel);
    }
    return {cancel.load() ? Outcome::Cancelled : Outcome::Inapplicable};
}

PluginTemplateResult createPluginFile(const PluginTemplateRequest& request, const std::atomic_bool& cancel) {
    using State = ProjectFileResult::Outcome;
    auto name = QDir::fromNativeSeparators(request.name);
    const auto& entry = request.entry;
    if (cancel.load()) {
        return {{State::Cancelled}};
    }
    if (request.root.isEmpty() || !validPluginPath(name) || !validPluginPath(entry.extension)
        || entry.extension.contains(u'/') || name.size() + entry.extension.size() > kMaxTemplateName
        || entry.body.size() > kMaxPluginEditUnits) {
        return {{State::UnsafePath}};
    }
    if (!name.endsWith(u'.' + entry.extension, Qt::CaseInsensitive)) {
        name += u'.' + entry.extension;
    }
    const TemplateContext variables{QFileInfo(name).completeBaseName(), QFileInfo(request.root).fileName(),
                                    qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER")), QDateTime::currentDateTime()};
    if (variables.name.size() > kMaxTemplateVariable || variables.projectName.size() > kMaxTemplateVariable
        || variables.user.size() > kMaxTemplateVariable) {
        return {{State::UnsafePath}};
    }
    auto text = expandFileTemplate(entry.body, variables);
    if (text.size() > kMaxPluginEditUnits) {
        return {{State::UnsafePath}};
    }
    const auto caret = text.indexOf(QStringLiteral("$0"));
    if (caret >= 0) {
        text.remove(caret, 2);
    }
    const QFileInfo location(request.selectedPath);
    if (!location.exists() || pluginLink(location)) {
        return {{State::UnsafePath}};
    }
    const auto directory = location.isDir() ? request.selectedPath : location.absolutePath();
    const ProjectFileChange change{ProjectFileChange::Kind::NewFile, directory, name, text.toUtf8()};
    return {changeProjectFile(ProjectLayout(request.root), change, cancel), static_cast<int>(std::max<qsizetype>(0, caret))};
}

}  // namespace je
