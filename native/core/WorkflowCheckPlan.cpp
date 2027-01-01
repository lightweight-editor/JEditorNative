#include "core/WorkflowCheckPlan.h"

#include "core/BeforeLaunch.h"
#include "core/SequencePackage.h"
#include "core/TestRunnerScript.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>

namespace je {
namespace {

using Mode = WorkflowCheck::Mode;
using Kind = RunConfig::Kind;
constexpr qint64 kMiB = 1024 * 1024;
constexpr qint64 kMaxFile = 128 * kMiB;
constexpr qint64 kReadBudget = 256 * kMiB;
constexpr qint64 kBlock = 64 * 1024;
constexpr qsizetype kMaxPreview = 128 * 1024;
constexpr qsizetype kMaxImportRoots = 128;

QString tr(const char* text) {
    return QCoreApplication::translate("WorkflowCheckPlan", text);
}

bool printable(const QString& text) {
    static const QRegularExpression controls(QStringLiteral(R"([\p{Cc}\p{Cf}\p{Zl}\p{Zp}])"));
    return !text.contains(controls);
}

bool localPath(const QString& text) {
    return printable(text) && !text.startsWith("//") && !text.startsWith("\\\\") && !text.contains("://");
}

bool sensitive(const QString& value) {
    static const QSet<QString> options{"--auth", "--user", "--username", "--proxy-user", "--header", "--key", "--passwd"};
    if (value.startsWith("--") && options.contains(value.section(u'=', 0, 0).toLower())) return true;
    static const QRegularExpression pattern(
        QStringLiteral(R"((?:pass(?:wd|word|phrase)?\b|token|secret|api[-_]?key|access[-_]?key|credential|authorization|bearer|cookie|private[-_]?key|auth[:=]|[^\s:]+://[^/]*@|(?:gh[pousr]|sk|xox[baprs])[-_][a-z0-9_-]{8,}))"),
        QRegularExpression::CaseInsensitiveOption);
    return value.contains(pattern);
}

QString safeArguments(const QStringList& arguments, bool python) {
    QStringList result;
    bool hidden = false;
    for (const auto& arg : arguments) {
        const bool secret = sensitive(arg);
        const bool attached = !python && arg.size() > 2 && (arg.startsWith("-u") || arg.startsWith("-p") || arg.startsWith("-H"));
        // Python 的 -u 控制輸出緩衝，不帶參數。 / Python's -u controls buffering and takes no value.
        const bool takesSecret = arg == "-p" || arg == "-H" || (!python && arg == "-u");
        if (hidden || secret || attached || !printable(arg)) result << QStringLiteral("•••");
        else result << (arg.contains(u' ') ? u'"' + arg + u'"' : arg);
        hidden = takesSecret || (secret && arg.startsWith(u'-') && !arg.contains(u'='));
        if (!arg.startsWith(u'-') || arg == "--" || arg == "-c" || arg == "-m") python = false;
    }
    return result.join(u' ');
}

bool deniedProgram(const QString& name) {
    const QFileInfo info(name);
    static const QSet<QString> wrappers{"cmd", "powershell", "pwsh", "bash", "dash", "fish", "ksh", "sh", "zsh",
                                        "wsl", "ssh", "docker", "podman", "cscript", "wscript"};
    static const QSet<QString> extensions{"bat", "cmd", "ps1", "vbs", "sh"};
    return !localPath(name) || wrappers.contains(info.completeBaseName().toLower()) || extensions.contains(info.suffix().toLower());
}

QString executable(const QString& program, const QString& directory) {
    if (program.trimmed().isEmpty() || deniedProgram(program)) return {};
    QString path;
    if (program.contains('/') || program.contains('\\')) {
        path = QDir(directory).absoluteFilePath(program);
    } else {
        auto search = qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
        search.removeIf([](const auto& folder) { return !localPath(folder) || !QDir::isAbsolutePath(folder); });
        if (search.isEmpty()) return {};
        path = QStandardPaths::findExecutable(program, search);
    }
    const QFileInfo info(path);
    const auto resolved = info.canonicalFilePath();
    if (!info.isFile() || !info.isExecutable() || resolved.isEmpty() || deniedProgram(path) || deniedProgram(resolved)) return {};
    // 保留虛擬環境的直譯器路徑。 / Preserve the virtual environment's interpreter path.
    return QDir::cleanPath(info.absoluteFilePath());
}

bool inside(const QString& root, const QString& path, bool directory) {
    if (!localPath(path)) return false;
    const QFileInfo info(path);
    const QString resolved = info.canonicalFilePath();
    return !resolved.isEmpty() && isInFolder(resolved, root) && (directory ? info.isDir() : info.isFile());
}

bool filtered(const QStringList& args) {
    static const QRegularExpression restricted(
        QStringLiteral(R"(^(?:-[km].*|--(?:lf|last-failed|stepwise|sw|collect-only|co|deselect|ignore|ignore-glob|junitxml|junit-xml|jeditor-targets|pyargs)(?:[=].*)?|@.*)$)"));
    return std::any_of(args.cbegin(), args.cend(), [](const auto& arg) {
        return !printable(arg) || sensitive(arg) || arg.contains("::") || arg.contains(restricted);
    });
}

const RunConfig* selected(const WorkflowCheckContext& project, const QString& name) {
    const RunConfig* result = nullptr;
    for (const auto& config : project.configs) {
        if (config.name != name) continue;
        if (result) return nullptr;
        result = &config;
    }
    return result;
}

QString bindingIssue(const WorkflowCheckContext& project, const RunConfig& config, Mode mode) {
    if (mode != Mode::Local && !isTestKind(config.kind)) return tr("Choose a test configuration.");
    if (mode == Mode::Ordered && config.kind != Kind::Pytest && config.kind != Kind::Tests)
        return tr("Choose a local pytest configuration.");
    if (config.kind == Kind::Shell || config.kind == Kind::DjangoServer || config.kind == Kind::FastApi || config.kind == Kind::Flask)
        return tr("Choose a local command without a shell or server.");
    if (mode != Mode::Local && filtered(QProcess::splitCommand(config.parameters) + QStringList{config.target}))
        return tr("Choose a complete test configuration without case filters or custom reports.");
    if (config.interpreter.isEmpty() && project.interpreter.isEmpty()) return tr("The project has no Python interpreter");
    if (deniedProgram(config.interpreter.isEmpty() ? project.interpreter : config.interpreter))
        return tr("Choose a readable local executable without a shell.");
    return {};
}

struct Files {
    const std::atomic_bool& cancel;
    qint64 remaining = kReadBudget;
    QHash<QString, QByteArray> cache = {};

    QByteArray read(const QString& path) {
        if (cache.contains(path)) return cache.value(path);
        QFile file(path);
        if (cancel || !file.open(QIODevice::ReadOnly) || file.size() > kMaxFile || file.size() > remaining) return {};
        QCryptographicHash hash(QCryptographicHash::Sha256);
        const auto expected = file.size();
        qint64 count = 0;
        while (!file.atEnd()) {
            const auto data = file.read(kBlock);
            count += data.size();
            remaining -= data.size();
            if (cancel || data.isEmpty() || remaining < 0 || count > expected) return {};
            hash.addData(data);
        }
        if (count != expected || file.error() != QFile::NoError) return {};
        cache.insert(path, hash.result());
        return hash.result();
    }
};

void append(QCryptographicHash& digest, const QStringList& values) {
    digest.addData(QJsonDocument(QJsonArray::fromStringList(values)).toJson(QJsonDocument::Compact));
}

struct Builder {
    const WorkflowCheckContext& project;
    const WorkflowCheck& check;
    const RunPreparationMode mode;
    const QStringList& localNodes;
    Files files;
    const QString root = QFileInfo(project.layout.root()).canonicalFilePath();
    const QProcessEnvironment inherited = QProcessEnvironment::systemEnvironment();
    QCryptographicHash config{QCryptographicHash::Sha256};
    QCryptographicHash sources{QCryptographicHash::Sha256};
    WorkflowCheckPlan result = {};
    QStringList lines = {};

    bool include(const QString& path, bool test) {
        const auto digest = files.read(path);
        if (digest.isEmpty()) return false;
        auto& hash = test ? sources : config;
        append(hash, {path, QFileInfo(path).canonicalFilePath()});
        hash.addData(digest);
        return true;
    }

    bool arguments(const RunCommand& command, bool tests) {
        static const QSet<QString> scripts{"py", "pyw", "js", "mjs", "rb", "lua", "pl", "cfg", "ini", "toml"};
        for (const auto& argument : command.arguments) {
            const auto name = argument.section(u'=', -1);
            if (!localPath(name) || !scripts.contains(QFileInfo(name).suffix().toLower()) || name == testRunnerPath()) continue;
            const QFileInfo info(QDir(command.workingDirectory), name);
            if (info.isFile() && !include(info.absoluteFilePath(), tests && name.endsWith(".py"))) return false;
        }
        return true;
    }

    bool moduleFiles(const RunCommand& command) {
        const auto index = command.arguments.indexOf("-m");
        if (index < 0) return true;
        const auto module = command.arguments.value(index + 1);
        static const QRegularExpression dotted(QStringLiteral(R"(^[\w-]+(?:\.[\w-]+){0,31}$)"));
        if (!dotted.match(module).hasMatch()) return true;
        auto folders = command.environment.value("PYTHONPATH").split(QDir::listSeparator(), Qt::SkipEmptyParts);
        folders.prepend(command.workingDirectory);
        folders.removeDuplicates();
        if (folders.size() > kMaxImportRoots) return false;
        // 不匯入專案程式，直接讀本機模組和套件進入點。
        // Read local module and package entry points without importing project code.
        const auto parts = module.split(u'.');
        for (const auto& folder : folders) {
            auto path = QDir::cleanPath(QDir(command.workingDirectory).absoluteFilePath(folder));
            // 專案可能從 /var 開啟，實體根目錄則在 /private/var。兩種寫法都要再核對實體位置。
            // A project opened under /var may resolve under /private/var. Check the resolved location for both spellings.
            if (!isInFolder(path, project.layout.root()) && !isInFolder(path, root)) continue;
            if (!inside(root, path, true)) continue;
            for (const auto& part : parts) {
                path = QDir(path).filePath(part);
                const QString init = path + "/__init__.py";
                if (QFileInfo::exists(init) && (!inside(root, init, false) || !include(init, false))) return false;
            }
            for (const auto& entry : {path + ".py", path + "/__main__.py"}) {
                if (QFileInfo::exists(entry) && (!inside(root, entry, false) || !include(entry, false))) return false;
            }
        }
        return true;
    }

    bool mappedFiles(const QString& cwd) {
        if (localNodes.isEmpty()) return true;
        if (localNodes.size() > SequencePlan::kLimit || !testFilesInside(root, cwd, localNodes)) return false;
        // Git 可能忽略測試檔和 conftest.py。只對本機報告已配對的路徑取樣。
        // Git can ignore tests and conftest.py. Sample paths matched by a local report only.
        QSet<QString> seen;
        for (const auto& node : localNodes) {
            const auto file = QDir(cwd).absoluteFilePath(node.section("::", 0, 0));
            if (!include(file, true)) return false;
            auto parent = QFileInfo(file).canonicalPath();
            while (isInFolder(parent, root) && !seen.contains(parent)) {
                seen.insert(parent);
                const auto fixture = QDir(parent).filePath("conftest.py");
                if (QFileInfo::exists(fixture) && (!inside(root, fixture, false) || !include(fixture, true))) return false;
                parent = QFileInfo(parent).absolutePath();
            }
        }
        return true;
    }

    QString checkTarget(const RunConfig& item, const QString& cwd, bool tests) {
        if (item.kind == Kind::Script || item.kind == Kind::DjangoManage) {
            const auto path = QDir(project.layout.root()).absoluteFilePath(item.target);
            if (item.target.isEmpty() || !localPath(item.target) || !inside(root, path, false) || !include(path, false))
                return tr("The script must be readable inside this project.");
        }
        if (tests && !item.target.isEmpty()) {
            const auto path = QDir(cwd).absoluteFilePath(item.target);
            if (!localPath(item.target) || (!inside(root, path, false) && !inside(root, path, true)))
                return tr("Choose a test file or directory inside this project.");
        }
        return {};
    }

    QString environment(const RunConfig& item, QStringList& names) {
        if (!item.envFile.isEmpty()) {
            const auto path = QDir(project.layout.root()).absoluteFilePath(item.envFile);
            QFile file(path);
            if (!localPath(item.envFile) || !inside(root, path, false) || !file.open(QIODevice::ReadOnly)
                || file.size() > kMiB || !include(path, false)) return tr("Check the environment file inside this project.");
            for (const auto& pair : parseDotEnv(QString::fromUtf8(file.read(kMiB)))) names.append(pair.first);
            lines << tr("Environment file · %1").arg(path);
        }
        for (const auto& pair : parseEnvironmentList(item.environment)) names.append(pair.first);
        static const QRegularExpression valid(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
        if (std::any_of(names.cbegin(), names.cend(), [](const auto& name) { return !valid.match(name).hasMatch(); }))
            return tr("Check the environment variable names.");
        return {};
    }

    QString build(const LaunchStep& step, bool main, const QString& directory, RunCommand& command, QStringList& names) {
        const auto& item = step.config;
        const auto external = step.kind == LaunchStep::Kind::Command;
        const auto program = external ? step.task.program : item.interpreter.isEmpty() ? project.interpreter : item.interpreter;
        const auto path = executable(program, directory);
        if (path.isEmpty() || !include(path, false)) return tr("Choose a readable local executable without a shell.");
        if (external) {
            command = externalCommand(step.task, project.layout.root(), inherited);
        } else {
            if (const auto issue = bindingIssue(project, item, main ? check.mode : Mode::Local); !issue.isEmpty()) return issue;
            if (const auto issue = checkTarget(item, directory, main && result.tests); !issue.isEmpty()) return issue;
            if (const auto issue = environment(item, names); !issue.isEmpty()) return issue;
            config.addData(QJsonDocument(runConfigsToJson({item})).toJson(QJsonDocument::Compact));
            command = buildRunCommand(item, project.layout, path, inherited, nullptr, mode);
        }
        if (command.program.isEmpty() || command.remote || !command.nativeArguments.isEmpty() || command.arguments.contains(QString()))
            return tr("Cannot prepare this local command.");
        command.program = path;
        if (!arguments(command, main && result.tests) || !moduleFiles(command)) return tr("Check the files used by this command.");
        return {};
    }

    QString testCommand(const RunCommand& command, const RunConfig& item) {
        const auto module = command.arguments.indexOf("-m");
        result.pytest = module >= 0 && command.arguments.value(module + 1) == "pytest";
        if (check.mode == Mode::Ordered && !result.pytest) return tr("Choose a local pytest configuration.");
        auto options = QProcess::splitCommand(item.interpreterOptions);
        if (options.contains("-m") || options.contains("-c") || filtered(options)
            || filtered(QProcess::splitCommand(command.environment.value("PYTEST_ADDOPTS"))))
            return tr("Choose a complete test configuration without case filters or custom reports.");
        return {};
    }

    QString add(const LaunchStep& step, bool main) {
        if (files.cancel) return tr("Cancelled");
        const bool external = step.kind == LaunchStep::Kind::Command;
        const auto& item = step.config;
        const auto folder = external ? step.task.workingDirectory.trimmed() : item.workingDirectory;
        const auto directory = QDir(project.layout.root()).absoluteFilePath(folder);
        if (root.isEmpty() || !localPath(folder) || !inside(root, directory, true))
            return tr("Choose a working directory inside this project.");
        const auto label = external ? tr("Local program") : workflowConfigLabel(item.name);
        lines << QStringLiteral("%1. %2").arg(result.commands.size() + 1).arg(label);
        RunCommand command;
        QStringList names;
        if (const auto error = build(step, main, directory, command, names); !error.isEmpty()) return error;
        if (main && result.tests) {
            if (const auto error = testCommand(command, item); !error.isEmpty()) return error;
            if (!mappedFiles(directory)) return tr("Check the files used by this command.");
        }
        append(config, {command.program, command.workingDirectory});
        append(config, command.arguments);
        auto values = command.environment.toStringList();
        values.sort();
        append(config, values);
        for (const auto& key : command.environment.keys()) {
            if (!inherited.contains(key) || inherited.value(key) != command.environment.value(key)) names.append(key);
        }
        names.removeDuplicates();
        names.sort();
        const bool python = !external || QFileInfo(command.program).baseName().startsWith("python", Qt::CaseInsensitive);
        lines << tr("Program · %1").arg(command.program) << tr("Arguments · %1").arg(safeArguments(command.arguments, python))
              << tr("Directory · %1").arg(command.workingDirectory);
        if (!names.isEmpty()) lines << tr("Environment · %1").arg(names.join(", "));
        result.commands << command;
        return {};
    }

    WorkflowCheckPlan finish(const QList<LaunchStep>& steps) {
        for (qsizetype i = 0; i < steps.size(); ++i) {
            result.error = add(steps.at(i), i + 1 == steps.size());
            if (!result.error.isEmpty()) return result;
        }
        auto keys = inherited.keys();
        keys.removeIf([](const auto& key) { return !printable(key) || key.contains(u'='); });
        keys.sort();
        lines << tr("Inherited environment names · %1").arg(keys.join(", "));
        result.preview = lines.join(u'\n');
        if (result.preview.size() > kMaxPreview) {
            result.preview.clear();
            result.error = tr("The command preview is too large. Simplify the configuration.");
        }
        result.configuration = config.result();
        result.sources = sources.result();
        return result;
    }
};

}  // namespace

QString workflowConfigLabel(const QString& name) {
    return printable(name) && !sensitive(name) ? name : tr("Hidden configuration name");
}

QString workflowBindingProblem(const WorkflowCheckContext& project, const WorkflowCheckBinding& binding, const WorkflowCheck& check) {
    if (project.layout.root().isEmpty() || !localPath(project.layout.root()) || project.remote)
        return tr("Workflow checks require a local project.");
    if (check.mode == Mode::Ordered && (!check.order.valid() || !std::all_of(check.order.nodes.cbegin(), check.order.nodes.cend(), shareableNode)))
        return tr("Check the requested pytest nodes and target.");
    if (const auto* task = std::get_if<BeforeLaunchTask>(&binding)) {
        if (check.mode != Mode::Local || task->kind != BeforeLaunchTask::Kind::ExternalCommand || task->program.trimmed().isEmpty()
            || deniedProgram(task->program)) return tr("Choose a local command without a shell or server.");
        return {};
    }
    const auto& name = std::get<QString>(binding);
    const auto* config = selected(project, name);
    if (name.isEmpty() || !config) return tr("Choose a local configuration for %1.").arg(check.slot);
    if (const auto issue = bindingIssue(project, *config, check.mode); !issue.isEmpty()) return issue;
    const auto plan = planBeforeLaunch(*config, project.configs);
    if (!plan.error.isEmpty()) return sensitive(plan.error) ? tr("Check the before-launch tasks.") : plan.error;
    for (const auto& step : plan.steps) {
        if (step.kind == LaunchStep::Kind::Configuration) {
            if (!selected(project, step.config.name)) return tr("The before-launch configuration name is ambiguous.");
            if (const auto issue = bindingIssue(project, step.config, Mode::Local); !issue.isEmpty()) return issue;
        } else if (step.task.program.trimmed().isEmpty() || deniedProgram(step.task.program)) {
            return tr("Choose a readable local executable without a shell.");
        }
    }
    return {};
}

WorkflowCheckPlan prepareWorkflowCheck(const WorkflowCheckContext& project, const WorkflowCheckBinding& binding,
                                       const WorkflowCheck& check, const std::atomic_bool& cancel,
                                       RunPreparationMode mode, const QStringList& localNodes) {
    const auto problem = workflowBindingProblem(project, binding, check);
    if (!problem.isEmpty() || cancel) {
        WorkflowCheckPlan failed;
        failed.error = cancel ? tr("Cancelled") : problem;
        return failed;
    }
    Builder builder{project, check, mode, localNodes, {cancel}};
    if (const auto* task = std::get_if<BeforeLaunchTask>(&binding))
        return builder.finish({LaunchStep{LaunchStep::Kind::Command, {}, *task, {}}});
    const auto& item = *selected(project, std::get<QString>(binding));
    auto steps = planBeforeLaunch(item, project.configs).steps;
    steps.append(LaunchStep{LaunchStep::Kind::Configuration, item, {}, {}});
    builder.result.tests = check.mode != Mode::Local;
    return builder.finish(steps);
}

bool WorkflowCheckPlan::matches(const WorkflowCheckPlan& other) const {
    return valid() && other.valid() && configuration == other.configuration && sources == other.sources;
}

SequencePlan matchWorkflowOrder(const SequencePlan& requested, const QMap<QString, QString>& local) {
    if (!requested.valid()) return {};
    SequencePlan matched;
    matched.target = requested.target;
    for (const auto& name : requested.nodes) {
        const auto it = local.constFind(name);
        if (!shareableNode(name) || it == local.cend() || !validTestNode(it.value())) return {};
        matched.nodes << it.value();
    }
    return matched;
}

}  // namespace je
