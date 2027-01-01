#include "core/RunConfig.h"

#include "core/FrameworkRun.h"
#include "core/ProjectLayout.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QProcess>
#include <QSet>
#include <QXmlStreamReader>

#include "core/TestRunnerScript.h"

namespace je {

namespace {

constexpr qint64 kMaxEnvironment = 1024 * 1024;
constexpr qint64 kMaxConfigFile = 8 * 1024 * 1024;
constexpr qint64 kImportBudget = 16 * 1024 * 1024;
constexpr int kConfigLimit = 512;

constexpr char kProjectDirMacro[] = "$PROJECT_DIR$";

QString absoluteIn(const QString& root, const QString& path) {
    if (path.isEmpty() || QDir::isAbsolutePath(path)) {
        return path;
    }
    return QDir::cleanPath(QDir(root).filePath(path));
}

QString unquote(QString value) {
    value = value.trimmed();
    if (value.size() >= 2 && (value.front() == u'"' || value.front() == u'\'') && value.back() == value.front()) {
        const bool doubleQuoted = value.front() == u'"';
        value = value.mid(1, value.size() - 2);
        if (doubleQuoted) {
            value.replace(QStringLiteral("\\n"), QStringLiteral("\n")).replace(QStringLiteral("\\\""), QStringLiteral("\""));
        }
        return value;
    }
    // 沒有引號時，# 之後是註解 / Without quotes, everything after # is a comment.
    const qsizetype comment = value.indexOf(QStringLiteral(" #"));
    return comment >= 0 ? value.left(comment).trimmed() : value;
}

void applyPairs(QProcessEnvironment& environment, const QList<std::pair<QString, QString>>& pairs) {
    for (const auto& [name, value] : pairs) {
        environment.insert(name, value);
    }
}

QStringList commandArguments(const RunConfig& config, const QString& projectRoot, RunPreparationMode mode) {
    QStringList arguments = QProcess::splitCommand(config.interpreterOptions);
    switch (config.kind) {
    case RunConfig::Kind::Shell: {
        const QString shell = QFileInfo(config.interpreter).completeBaseName().toLower();
        if (shell == QStringLiteral("pwsh") || shell == QStringLiteral("powershell")) {
            arguments << QStringLiteral("-File");
        }
        arguments.append(absoluteIn(projectRoot, config.target));
        break;
    }
    case RunConfig::Kind::Script:
        arguments.append(absoluteIn(projectRoot, config.target));
        break;
    case RunConfig::Kind::Module:
        arguments << QStringLiteral("-m") << config.target;
        break;
    case RunConfig::Kind::Tox:
        arguments << QStringLiteral("-m") << QStringLiteral("tox");
        if (!config.target.isEmpty()) {
            arguments << QStringLiteral("-e") << config.target;
        }
        break;
    case RunConfig::Kind::Sphinx:
        arguments << QStringLiteral("-m") << QStringLiteral("sphinx") << QProcess::splitCommand(config.parameters);
        arguments << absoluteIn(projectRoot, config.target.isEmpty() ? QStringLiteral("docs") : config.target);
        arguments << absoluteIn(projectRoot, config.outputDirectory.isEmpty() ? QStringLiteral("docs/_build/html")
                                                                              : config.outputDirectory);
        return arguments;
    case RunConfig::Kind::Trial:
    case RunConfig::Kind::Nose: {
        // Trial 的選項必須放在測試名稱之前 / Trial requires options before the test names.
        const bool trial = config.kind == RunConfig::Kind::Trial;
        arguments << QStringLiteral("-m") << (trial ? QStringLiteral("twisted.trial") : QStringLiteral("nose"));
        arguments.append(QProcess::splitCommand(config.parameters));
        if (!config.target.isEmpty()) {
            arguments.append(config.target);
        } else if (trial) {
            arguments.append(QStringLiteral("tests"));
        }
        return arguments;
    }
    case RunConfig::Kind::Pytest:
    case RunConfig::Kind::Tests:
        arguments << QStringLiteral("-m") << QStringLiteral("pytest");
        if (!config.target.isEmpty()) {
            arguments.append(config.target);
        }
        break;
    case RunConfig::Kind::Unittest:
    case RunConfig::Kind::Doctest:
        // 內嵌的執行器：和 pytest 一樣寫 JUnit XML / The embedded runner, writing JUnit XML as pytest does.
        arguments << (mode == RunPreparationMode::Preview ? testRunnerPath() : ensureTestRunner())
                  << (config.kind == RunConfig::Kind::Doctest ? QStringLiteral("--mode=doctest") : QStringLiteral("--mode=unittest"));
        if (!config.target.isEmpty()) {
            arguments.append(config.target);
        }
        break;
    case RunConfig::Kind::DjangoServer:
    case RunConfig::Kind::DjangoManage:
    case RunConfig::Kind::Flask:
    case RunConfig::Kind::FastApi:
        // 參數已經放在框架指令的正確位置 / The framework command already places the parameters.
        arguments.append(frameworkArguments(config, projectRoot));
        return arguments;
    }
    arguments.append(QProcess::splitCommand(config.parameters));
    return arguments;
}

}  // namespace

QString runKindName(RunConfig::Kind kind) {
    switch (kind) {
    case RunConfig::Kind::Module:
        return QStringLiteral("module");
    case RunConfig::Kind::Pytest:
        return QStringLiteral("pytest");
    case RunConfig::Kind::Unittest:
        return QStringLiteral("unittest");
    case RunConfig::Kind::Doctest:
        return QStringLiteral("doctest");
    case RunConfig::Kind::Tests:
        return QStringLiteral("tests");
    case RunConfig::Kind::Tox:
        return QStringLiteral("tox");
    case RunConfig::Kind::Sphinx:
        return QStringLiteral("sphinx");
    case RunConfig::Kind::Trial:
        return QStringLiteral("trial");
    case RunConfig::Kind::Nose:
        return QStringLiteral("nose");
    case RunConfig::Kind::Shell:
        return QStringLiteral("shell");
    case RunConfig::Kind::DjangoServer:
        return QStringLiteral("django");
    case RunConfig::Kind::DjangoManage:
        return QStringLiteral("django-manage");
    case RunConfig::Kind::Flask:
        return QStringLiteral("flask");
    case RunConfig::Kind::FastApi:
        return QStringLiteral("fastapi");
    case RunConfig::Kind::Script:
        break;
    }
    return QStringLiteral("script");
}

bool isTestKind(RunConfig::Kind kind) {
    // 只有這些執行器接受 Tests 面板附加的 JUnit 參數。
    // Only these runners accept the JUnit arguments appended by the Tests panel.
    return kind == RunConfig::Kind::Pytest || kind == RunConfig::Kind::Unittest || kind == RunConfig::Kind::Doctest
           || kind == RunConfig::Kind::Tests;
}

RunConfig::Kind runKindFromName(const QString& name) {
    using Kind = RunConfig::Kind;
    for (const auto kind : {Kind::Module, Kind::Pytest, Kind::Unittest, Kind::Doctest, Kind::Tests,
                            Kind::Tox, Kind::Sphinx, Kind::Trial, Kind::Nose, Kind::Shell, Kind::DjangoServer,
                            Kind::DjangoManage, Kind::Flask, Kind::FastApi}) {
        if (runKindName(kind) == name) {
            return kind;
        }
    }
    return RunConfig::Kind::Script;
}

QList<std::pair<QString, QString>> parseDotEnv(const QString& text) {
    QList<std::pair<QString, QString>> result;
    for (QString line : text.split(u'\n')) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith(u'#')) {
            continue;
        }
        if (line.startsWith(QStringLiteral("export "))) {
            line = line.mid(QStringLiteral("export ").size()).trimmed();
        }
        const qsizetype equals = line.indexOf(u'=');
        if (equals <= 0) {
            continue;
        }
        result.append({line.left(equals).trimmed(), unquote(line.mid(equals + 1))});
    }
    return result;
}

QList<std::pair<QString, QString>> parseEnvironmentList(const QString& text) {
    QList<std::pair<QString, QString>> result;
    for (const QString& part : text.split(u';', Qt::SkipEmptyParts)) {
        const qsizetype equals = part.indexOf(u'=');
        if (equals > 0) {
            result.append({part.left(equals).trimmed(), part.mid(equals + 1)});
        }
    }
    return result;
}

RunCommand buildRunCommand(const RunConfig& config, const QString& projectRoot, const QString& interpreter,
                           const QProcessEnvironment& base) {
    return buildRunCommand(config, ProjectLayout(projectRoot), interpreter, base);
}

RunCommand buildRunCommand(const RunConfig& config, const ProjectLayout& layout, const QString& interpreter,
                           const QProcessEnvironment& base, QString* error, RunPreparationMode mode) {
    const QString& projectRoot = layout.root();
    RunConfig effective = config;
    const QString python = config.interpreter.isEmpty() ? interpreter : config.interpreter;
    if (effective.kind == RunConfig::Kind::Tests && !interpreterHasPackage(python, QStringLiteral("pytest"))) {
        effective.kind = RunConfig::Kind::Unittest;
    }
    RunCommand command;
    if (config.kind == RunConfig::Kind::Shell) {
        // cmd 與批次檔會重新解讀特殊字元 / cmd and batch wrappers reinterpret argument metacharacters.
        const QFileInfo shell(config.interpreter);
        const QString suffix = shell.suffix().toLower();
        if (config.interpreter.trimmed().isEmpty() || config.target.trimmed().isEmpty()
            || shell.completeBaseName().compare(QStringLiteral("cmd"), Qt::CaseInsensitive) == 0
            || suffix == QStringLiteral("cmd") || suffix == QStringLiteral("bat")) {
            return {};
        }
        command.program = config.interpreter;
    } else {
        command.program = python;
    }
    command.arguments = commandArguments(effective, projectRoot, mode);
    command.workingDirectory =
        config.workingDirectory.isEmpty() ? projectRoot : absoluteIn(projectRoot, config.workingDirectory);
    command.environment = base;
    if (!config.envFile.isEmpty()) {
        QFile file(absoluteIn(projectRoot, config.envFile));
        const auto bytes = file.open(QIODevice::ReadOnly) ? file.read(kMaxEnvironment + 1) : QByteArray();
        if (!file.isOpen() || file.error() != QFile::NoError || bytes.size() > kMaxEnvironment) {
            if (error) {
                *error = QCoreApplication::translate("RunConfig", "Cannot read the environment file or it exceeds 1 MiB.");
            }
            return {};
        }
        applyPairs(command.environment, parseDotEnv(QString::fromUtf8(bytes)));
    }
    // 設定頁的 Django 設定模組在 .env 之後、設定自己的變數之前套用，明確寫的變數仍然優先。
    // The Django settings module of the form applies after the .env file and before the configuration's own
    // variables, which still win.
    const bool django = config.kind == RunConfig::Kind::DjangoServer || config.kind == RunConfig::Kind::DjangoManage;
    if (django && !config.settingsModule.trimmed().isEmpty()) {
        command.environment.insert(QStringLiteral("DJANGO_SETTINGS_MODULE"), config.settingsModule.trimmed());
    }
    applyPairs(command.environment, parseEnvironmentList(config.environment));
    if (config.kind == RunConfig::Kind::Shell) {
        return command;
    }
    // 維持原本的 src 慣例。使用者明確標記時由該標記決定，避免重複或帶入已排除目錄。
    // Keep the implicit src default unless an explicit mark overrides it.
    auto pythonPath = layout.workspaceFolders();
    const QString src = QDir(projectRoot).filePath(QStringLiteral("src"));
    if (!projectRoot.isEmpty() && !layout.roleAt(src) && QFileInfo(src).isDir()) {
        pythonPath.insert(1, src);
    }
    for (auto& folder : pythonPath) {
        folder = QDir::toNativeSeparators(folder);
    }
    const QString existing = command.environment.value(QStringLiteral("PYTHONPATH"));
    if (!existing.isEmpty()) {
        pythonPath.append(existing);
    }
    command.environment.insert(QStringLiteral("PYTHONPATH"), pythonPath.join(QDir::listSeparator()));
    return command;
}

namespace {

constexpr char kTaskConfiguration[] = "configuration";
constexpr char kTaskCommand[] = "command";

QJsonArray tasksToJson(const QList<BeforeLaunchTask>& tasks) {
    QJsonArray array;
    for (const BeforeLaunchTask& task : tasks) {
        if (task.kind == BeforeLaunchTask::Kind::RunConfiguration) {
            array.append(QJsonObject{{"type", kTaskConfiguration}, {"configuration", task.configuration}});
            continue;
        }
        array.append(QJsonObject{
            {"type", kTaskCommand},
            {"name", task.name},
            {"program", task.program},
            {"arguments", task.arguments},
            {"workingDirectory", task.workingDirectory},
        });
    }
    return array;
}

QList<BeforeLaunchTask> tasksFromJson(const QJsonArray& array) {
    QList<BeforeLaunchTask> tasks;
    for (const QJsonValue& value : array) {
        const QJsonObject object = value.toObject();
        BeforeLaunchTask task;
        const QString type = object.value("type").toString();
        if (type == QLatin1StringView(kTaskConfiguration)) {
            task.kind = BeforeLaunchTask::Kind::RunConfiguration;
            task.configuration = object.value("configuration").toString();
            if (!task.configuration.isEmpty()) {
                tasks.append(task);
            }
        } else if (type == QLatin1StringView(kTaskCommand)) {
            task.name = object.value("name").toString();
            task.program = object.value("program").toString();
            task.arguments = object.value("arguments").toString();
            task.workingDirectory = object.value("workingDirectory").toString();
            tasks.append(task);
        }
    }
    return tasks;
}

}  // namespace

QJsonArray runConfigsToJson(const QList<RunConfig>& configs) {
    QJsonArray array;
    for (const RunConfig& config : configs) {
        array.append(QJsonObject{
            {"name", config.name},
            {"kind", runKindName(config.kind)},
            {"target", config.target},
            {"parameters", config.parameters},
            {"interpreterOptions", config.interpreterOptions},
            {"workingDirectory", config.workingDirectory},
            {"environment", config.environment},
            {"envFile", config.envFile},
            {"interpreter", config.interpreter},
            {"outputDirectory", config.outputDirectory},
            {"beforeLaunch", tasksToJson(config.beforeLaunch)},
            {"activateToolWindow", config.activateToolWindow},
            {"host", config.host},
            {"port", config.port},
            {"settingsModule", config.settingsModule},
            {"noReload", config.noReload},
            {"frameworkDebug", config.frameworkDebug},
        });
    }
    return array;
}

QList<RunConfig> runConfigsFromJson(const QJsonArray& array) {
    QList<RunConfig> configs;
    for (const QJsonValue& value : array) {
        const QJsonObject object = value.toObject();
        RunConfig config;
        config.name = object.value("name").toString();
        config.kind = runKindFromName(object.value("kind").toString());
        config.target = object.value("target").toString();
        config.parameters = object.value("parameters").toString();
        config.interpreterOptions = object.value("interpreterOptions").toString();
        config.workingDirectory = object.value("workingDirectory").toString();
        config.environment = object.value("environment").toString();
        config.envFile = object.value("envFile").toString();
        config.interpreter = object.value("interpreter").toString();
        config.outputDirectory = object.value("outputDirectory").toString();
        // 舊檔案沒有這兩個欄位：沒有前置工作，照常帶出 Run 視窗。
        // Older files lack both fields: no tasks, and the Run window comes forward as before.
        config.beforeLaunch = tasksFromJson(object.value("beforeLaunch").toArray());
        config.activateToolWindow = object.value("activateToolWindow").toBool(true);
        // 網頁框架的欄位；舊檔案沒有，讀成預設值 / The web framework fields; older files lack them and read as defaults.
        config.host = object.value("host").toString();
        config.port = object.value("port").toInt();
        config.settingsModule = object.value("settingsModule").toString();
        config.noReload = object.value("noReload").toBool();
        config.frameworkDebug = object.value("frameworkDebug").toBool();
        if (!config.name.isEmpty()) {
            configs.append(config);
        }
    }
    return configs;
}

namespace {

// 一個 PyCharm <configuration> 元素讀到的選項 / The options read from one PyCharm <configuration> element.
struct PyCharmConfiguration {
    QString name;
    QString type;
    QHash<QString, QString> options;
    QStringList environment;
    QList<BeforeLaunchTask> beforeLaunch;
    bool activateToolWindow = true;
};

constexpr char kToolActionPrefix[] = "Tool_";

// PyCharm 的外部工具以 actionId「Tool_群組_名稱」引用，定義在 IDE 設定裡而不在專案中，
// 所以只留下名稱，程式由使用者補上。
// PyCharm refers to an external tool by actionId "Tool_<group>_<name>"; the tool itself lives in the
// IDE settings, not the project, so only its name is kept and the user fills in the program.
std::optional<BeforeLaunchTask> pyCharmTask(const QXmlStreamAttributes& attributes) {
    if (attributes.value("enabled") == QStringLiteral("false")) {
        return std::nullopt;
    }
    BeforeLaunchTask task;
    const auto name = attributes.value("name");
    if (name == QStringLiteral("RunConfigurationTask")) {
        task.kind = BeforeLaunchTask::Kind::RunConfiguration;
        task.configuration = attributes.value("run_configuration_name").toString();
        return task.configuration.isEmpty() ? std::nullopt : std::optional<BeforeLaunchTask>(task);
    }
    if (name == QStringLiteral("ToolBeforeRunTask")) {
        QString action = attributes.value("actionId").toString();
        if (!action.startsWith(QLatin1StringView(kToolActionPrefix))) {
            return std::nullopt;
        }
        action = action.mid(QLatin1StringView(kToolActionPrefix).size());
        const qsizetype separator = action.indexOf(u'_');
        task.name = separator >= 0 ? action.mid(separator + 1) : action;
        return task.name.isEmpty() ? std::nullopt : std::optional<BeforeLaunchTask>(task);
    }
    return std::nullopt;
}

void readBeforeLaunch(QXmlStreamReader& reader, PyCharmConfiguration& configuration) {
    while (reader.readNextStartElement()) {
        if (reader.name() == QStringLiteral("option")) {
            if (const auto task = pyCharmTask(reader.attributes())) {
                configuration.beforeLaunch.append(*task);
            }
        }
        reader.skipCurrentElement();
    }
}

void readConfigurationBody(QXmlStreamReader& reader, PyCharmConfiguration& configuration) {
    while (reader.readNextStartElement()) {
        const QXmlStreamAttributes attributes = reader.attributes();
        // <method v="2"> 是 Before launch 清單 / <method v="2"> holds the Before launch list.
        if (reader.name() == QStringLiteral("method")) {
            readBeforeLaunch(reader, configuration);
            continue;
        }
        if (reader.name() == QStringLiteral("option")) {
            configuration.options.insert(attributes.value("name").toString(), attributes.value("value").toString());
        } else if (reader.name() == QStringLiteral("env")) {
            configuration.environment.append(
                QStringLiteral("%1=%2").arg(attributes.value("name").toString(), attributes.value("value").toString()));
        }
        // envs 之類的容器要往下讀，其餘的略過 / Containers such as envs are read into; anything else is skipped.
        if (reader.name() == QStringLiteral("envs")) {
            readConfigurationBody(reader, configuration);
        } else {
            reader.skipCurrentElement();
        }
    }
}

std::optional<RunConfig> toRunConfig(const PyCharmConfiguration& source, const QString& projectRoot) {
    const auto option = [&source, &projectRoot](const char* name) {
        return source.options.value(QLatin1StringView(name)).replace(QLatin1StringView(kProjectDirMacro), projectRoot);
    };
    RunConfig config;
    config.name = source.name;
    config.parameters = option("PARAMETERS");
    config.interpreterOptions = option("INTERPRETER_OPTIONS");
    config.workingDirectory = option("WORKING_DIRECTORY");
    config.environment = source.environment.join(u';');
    config.interpreter = option("SDK_HOME");
    config.envFile = option("ENV_FILES").section(u';', 0, 0);
    config.beforeLaunch = source.beforeLaunch;
    config.activateToolWindow = source.activateToolWindow;
    if (applyPyCharmFramework(source.type, option, source.environment, projectRoot, config)) {
        return config;
    }
    if (source.type == QStringLiteral("PythonConfigurationType")) {
        config.kind = option("MODULE_MODE") == QStringLiteral("true") ? RunConfig::Kind::Module : RunConfig::Kind::Script;
        config.target = option("SCRIPT_NAME");
        return config.target.isEmpty() ? std::nullopt : std::optional<RunConfig>(config);
    }
    if (source.type == QStringLiteral("tests")) {
        config.kind = RunConfig::Kind::Pytest;
        config.target = option("_new_target").remove(u'"');
        config.parameters = option("_new_additionalArguments").remove(u'"');
        return config;
    }
    return std::nullopt;
}

}  // namespace

QList<RunConfig> parsePyCharmRunConfigs(const QString& xml, const QString& projectRoot) {
    QList<RunConfig> configs;
    QXmlStreamReader reader(xml);
    while (!reader.atEnd() && configs.size() <= kConfigLimit) {
        if (reader.readNext() == QXmlStreamReader::DTD) {
            return {};
        }
        if (!reader.isStartElement() || reader.name() != QStringLiteral("configuration")) {
            continue;
        }
        PyCharmConfiguration source;
        source.name = reader.attributes().value("name").toString();
        source.type = reader.attributes().value("type").toString();
        source.activateToolWindow = reader.attributes().value("activateToolWindowBeforeRun") != QStringLiteral("false");
        // 範本（default="true"）不是真正的設定 / Templates (default="true") are not real configurations.
        const bool isTemplate = reader.attributes().value("default") == QStringLiteral("true");
        readConfigurationBody(reader, source);
        if (!isTemplate && !source.name.isEmpty()) {
            if (const std::optional<RunConfig> config = toRunConfig(source, projectRoot)) {
                configs.append(*config);
            }
        }
    }
    return configs;
}

namespace {

bool plainConfig(const QFileInfo& file) {
    return !file.isSymLink() && !file.isShortcut() && !file.isJunction();
}

QStringList configurationPaths(const QDir& root, const std::atomic_bool* cancel, bool& limited) {
    QStringList files;
    const auto appendFolder = [&](const QString& folder, const QString& pattern) {
        if (!plainConfig(QFileInfo(folder))) {
            return;
        }
        QDirIterator it(folder, {pattern}, QDir::Files | QDir::NoSymLinks);
        QStringList sorted;
        while ((!cancel || !*cancel) && it.hasNext()) {
            if (files.size() + sorted.size() >= kConfigLimit) {
                limited = true;
                break;
            }
            const auto entry = it.nextFileInfo();
            if (plainConfig(entry)) {
                sorted.append(entry.absoluteFilePath());
            }
        }
        sorted.sort();
        files.append(sorted);
    };
    const QDir idea(root.filePath(".idea"));
    if (plainConfig(QFileInfo(idea.path()))) {
        const QFileInfo workspace(idea.filePath("workspace.xml"));
        if (workspace.isFile() && plainConfig(workspace)) {
            files.append(workspace.filePath());
        }
        appendFolder(idea.filePath("runConfigurations"), "*.xml");
    }
    appendFolder(root.filePath(".run"), "*.run.xml");
    return files;
}

}  // namespace

RunImport importPyCharmRunConfigs(const QString& projectRoot, const std::atomic_bool* cancel) {
    RunImport result;
    if (projectRoot.isEmpty() || (cancel && *cancel)) {
        return result;
    }
    const auto files = configurationPaths(QDir(projectRoot), cancel, result.limited);
    QSet<QString> names;
    qint64 budget = kImportBudget;
    for (const QString& path : files) {
        if (cancel && *cancel) {
            return {};
        }
        QFile file(path);
        const auto limit = std::min(kMaxConfigFile, budget);
        if (!file.open(QIODevice::ReadOnly) || file.size() > limit) {
            result.limited = true;
            continue;
        }
        const auto bytes = file.read(limit + 1);
        if (bytes.size() > limit || file.error() != QFile::NoError) {
            result.limited = true;
            continue;
        }
        budget -= bytes.size();
        for (const auto& config : parsePyCharmRunConfigs(QString::fromUtf8(bytes), projectRoot)) {
            if (result.items.size() >= kConfigLimit) {
                result.limited = true;
                return result;
            }
            if (!names.contains(config.name)) {
                names.insert(config.name);
                result.items.append(config);
            }
        }
    }
    return result;
}

RunConfig configForFile(const QString& path) {
    RunConfig config;
    config.name = QFileInfo(path).completeBaseName();
    const QString fileName = QFileInfo(path).fileName();
    // test_*.py 與 *_test.py 用 pytest 跑，和 PyCharm 的預設一樣
    // test_*.py and *_test.py run under pytest, as PyCharm does by default.
    const bool isTest = fileName.startsWith(QStringLiteral("test_")) || fileName.endsWith(QStringLiteral("_test.py"));
    config.kind = isTest ? RunConfig::Kind::Pytest : RunConfig::Kind::Script;
    config.target = QFileInfo(path).absoluteFilePath();
    return config;
}

}  // namespace je
