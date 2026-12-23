#include "core/DevContainer.h"

#include "core/ConsoleProcess.h"
#include "core/LspTypes.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <functional>

namespace je {

namespace {

constexpr qint64 kMaxConfigBytes = 1024 * 1024;
constexpr qsizetype kIdChars = 24;
constexpr int kMaxPort = 65535;
constexpr qsizetype kMaxNameChars = 40;
constexpr qsizetype kMinHiddenChars = 6;
constexpr qsizetype kProjectIdChars = 8;
// 什麼都不做、但收到停止訊號就立刻結束的行程，並順便回收孤兒行程
// Does nothing, ends at once when told to stop, and reaps orphans while waiting.
constexpr char kKeepAlive[] = "trap 'exit 0' TERM; while sleep 1 & wait $!; do :; done";

QString tr(const char* text) {
    return QCoreApplication::translate("DevContainer", text);
}

struct Variables {
    QString project;
    QString workspace;
    QString id;
    const QProcessEnvironment* environment = nullptr;
};

QString lastPart(const QString& path) {
    return QDir::fromNativeSeparators(path).section(u'/', -1);
}

QString variableValue(const QRegularExpressionMatch& match, const Variables& values) {
    const QString name = match.captured(1);
    if (name == QLatin1String("localWorkspaceFolder")) {
        return QDir::toNativeSeparators(values.project);
    }
    if (name == QLatin1String("localWorkspaceFolderBasename")) {
        return lastPart(values.project);
    }
    if (name == QLatin1String("containerWorkspaceFolder")) {
        return values.workspace;
    }
    if (name == QLatin1String("containerWorkspaceFolderBasename")) {
        return lastPart(values.workspace);
    }
    if (name == QLatin1String("devcontainerId")) {
        return values.id;
    }
    return values.environment->value(match.captured(2), match.captured(3));
}

QString substituted(const QString& text, const Variables& values) {
    static const QRegularExpression pattern(QStringLiteral(
        R"(\$\{(localWorkspaceFolder|localWorkspaceFolderBasename|containerWorkspaceFolder|containerWorkspaceFolderBasename|devcontainerId|(?:localEnv|env):([^:}]+)(?::([^}]*))?)\})"));
    QString result;
    qsizetype last = 0;
    for (auto it = pattern.globalMatch(text); it.hasNext();) {
        const auto match = it.next();
        result += QStringView(text).mid(last, match.capturedStart() - last);
        result += variableValue(match, values);
        last = match.capturedEnd();
    }
    return result + QStringView(text).mid(last);
}

QJsonValue substituted(const QJsonValue& value, const Variables& values) {
    if (value.isString()) {
        return substituted(value.toString(), values);
    }
    if (value.isArray()) {
        QJsonArray result;
        for (const auto& item : value.toArray()) {
            result.append(substituted(QJsonValue(item), values));
        }
        return result;
    }
    if (value.isObject()) {
        QJsonObject result;
        const QJsonObject object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) {
            result.insert(it.key(), substituted(QJsonValue(it.value()), values));
        }
        return result;
    }
    return value;
}

// 字串或字串陣列 / A string or an array of strings.
QStringList texts(const QJsonValue& value) {
    if (value.isString()) {
        return {value.toString()};
    }
    QStringList result;
    for (const auto& item : value.toArray()) {
        if (item.isString()) {
            result.append(item.toString());
        }
    }
    return result;
}

QMap<QString, QString> variableMap(const QJsonValue& value) {
    static const QRegularExpression name(QStringLiteral(R"(\A[A-Za-z_][A-Za-z0-9_.-]*\z)"));
    QMap<QString, QString> result;
    const QJsonObject object = value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (name.match(it.key()).hasMatch() && !it->isNull()) {
            result.insert(it.key(), it->toVariant().toString());
        }
    }
    return result;
}

// 字串交給容器裡的 shell，陣列直接執行，物件是好幾個有名稱的指令
// A string goes to the container's shell, an array runs as it is, and an object holds several named commands.
QList<QStringList> commands(const QJsonValue& value) {
    if (value.isString()) {
        return value.toString().trimmed().isEmpty() ? QList<QStringList>()
                                                    : QList<QStringList>{{QStringLiteral("/bin/sh"), QStringLiteral("-c"), value.toString()}};
    }
    if (value.isArray()) {
        const QStringList parts = texts(value);
        return parts.isEmpty() ? QList<QStringList>() : QList<QStringList>{parts};
    }
    QList<QStringList> result;
    const QJsonObject object = value.toObject();
    for (const auto& item : object) {
        if (!item.isObject()) {
            result += commands(item);
        }
    }
    return result;
}

QString commandText(const QStringList& command) {
    return command.size() == 3 && command.at(1) == QLatin1String("-c") ? command.last() : command.join(u' ');
}

QString absoluteIn(const QString& folder, const QString& path) {
    return QDir::cleanPath(QDir(folder).filePath(QDir::fromNativeSeparators(path)));
}

// --mount 的值是 CSV，路徑裡有逗號或引號時整欄要加引號 / A --mount value is CSV, so a field with a comma or quote is quoted.
QString mountField(const QString& key, const QString& value) {
    QString field = key + u'=' + value;
    if (field.contains(u',') || field.contains(u'"')) {
        field = u'"' + field.replace(QStringLiteral("\""), QStringLiteral("\"\"")) + u'"';
    }
    return field;
}

QStringList mountsOf(const QJsonValue& value) {
    QStringList result;
    for (const auto& item : value.toArray()) {
        if (item.isString()) {
            result.append(item.toString());
        } else if (const QJsonObject mount = item.toObject(); !mount.isEmpty()) {
            QStringList fields;
            for (auto it = mount.begin(); it != mount.end(); ++it) {
                fields.append(mountField(it.key(), it->toVariant().toString()));
            }
            result.append(fields.join(u','));
        }
    }
    return result;
}

// 只在這台電腦上公開，不讓區域網路連進來 / Published on this computer only, not to the local network.
QStringList publishedPorts(const QJsonObject& json) {
    QStringList result;
    const auto add = [&result](const QJsonValue& value) {
        const int port = value.toInt(value.toString().toInt());
        const QString text = port > 0 && port <= kMaxPort ? QStringLiteral("127.0.0.1:%1:%1").arg(port) : QString();
        if (!text.isEmpty() && !result.contains(text)) {
            result.append(text);
        }
        return !text.isEmpty();
    };
    for (const auto& port : json.value("forwardPorts").toArray()) {
        add(port);
    }
    const QJsonValue app = json.value("appPort");
    const QJsonArray ports = app.isArray() ? app.toArray() : QJsonArray{app};
    for (const auto& port : ports) {
        if (!add(port) && port.isString() && !port.toString().startsWith(u'-')) {
            result.append(port.toString());
        }
    }
    return result;
}

void readSource(const QJsonObject& json, const QString& folder, DevContainerConfig& config) {
    const QJsonObject build = json.value("build").toObject();
    const QString dockerfile = build.value("dockerfile").toString(json.value("dockerFile").toString());
    config.image = json.value("image").toString();
    for (const QString& file : texts(json.value("dockerComposeFile"))) {
        config.composeFiles.append(absoluteIn(folder, file));
    }
    config.service = json.value("service").toString();
    config.runServices = texts(json.value("runServices"));
    if (!dockerfile.isEmpty()) {
        config.dockerfile = absoluteIn(folder, dockerfile);
        config.context = absoluteIn(folder, build.value("context").toString(json.value("context").toString(QStringLiteral("."))));
    }
    config.target = build.value("target").toString();
    config.buildArgs = variableMap(build.value("args"));
    config.buildOptions = texts(build.value("options"));
    for (const QString& cache : texts(build.value("cacheFrom"))) {
        config.buildOptions << QStringLiteral("--cache-from") << cache;
    }
}

void readContainer(const QJsonObject& json, DevContainerConfig& config) {
    config.name = json.value("name").toString(lastPart(config.project));
    config.workspaceMount = json.value("workspaceMount").toString();
    config.mounts = mountsOf(json.value("mounts"));
    config.containerEnv = variableMap(json.value("containerEnv"));
    config.remoteEnv = variableMap(json.value("remoteEnv"));
    config.containerUser = json.value("containerUser").toString();
    config.remoteUser = json.value("remoteUser").toString();
    config.publish = publishedPorts(json);
    config.runArgs = texts(json.value("runArgs"));
    config.init = json.value("init").toBool();
    config.privileged = json.value("privileged").toBool();
    config.capAdd = texts(json.value("capAdd"));
    config.securityOpt = texts(json.value("securityOpt"));
    // Compose 的服務預設照自己的指令跑 / A Compose service keeps its own command by default.
    config.overrideCommand = json.value("overrideCommand").toBool(config.composeFiles.isEmpty());
    config.stopOnExit = json.value("shutdownAction").toString() != QLatin1String("none");
    config.featureNames = json.value("features").toObject().keys();
    config.features = !config.featureNames.isEmpty();
    const QString python = json.value("customizations").toObject().value("vscode").toObject().value("settings").toObject()
                               .value("python.defaultInterpreterPath").toString();
    config.python = remoteProgramAllowed(python) ? python : QStringLiteral("python3");
    for (const char* key : {"onCreateCommand", "updateContentCommand", "postCreateCommand"}) {
        config.createCommands += commands(json.value(QLatin1String(key)));
    }
    config.startCommands = commands(json.value("postStartCommand"));
    config.attachCommands = commands(json.value("postAttachCommand"));
    QStringList host;
    for (const QStringList& command : commands(json.value("initializeCommand"))) {
        host.append(commandText(command));
    }
    config.hostCommand = host.join(QStringLiteral("; "));
}

QString problemWith(const DevContainerConfig& config) {
    static const QRegularExpression user(QStringLiteral(R"(\A(?:[A-Za-z0-9_][A-Za-z0-9_.-]*(?::[A-Za-z0-9_][A-Za-z0-9_.-]*)?)?\z)"));
    static const QRegularExpression service(QStringLiteral(R"(\A[A-Za-z0-9_][A-Za-z0-9_.-]*\z)"));
    const auto allowed = [](const QStringList& names) {
        return std::all_of(names.cbegin(), names.cend(), [](const QString& name) { return service.match(name).hasMatch(); });
    };
    if (config.image.isEmpty() && config.dockerfile.isEmpty() && config.composeFiles.isEmpty()) {
        return tr("devcontainer.json names no image, Dockerfile or Compose file.");
    }
    if (config.image.startsWith(u'-') || !user.match(config.containerUser).hasMatch() || !user.match(config.remoteUser).hasMatch()) {
        return tr("devcontainer.json contains an image or user name that is not valid.");
    }
    if (!config.composeFiles.isEmpty() && !allowed(QStringList{config.service} + config.runServices)) {
        return tr("devcontainer.json must name the Compose service to work in (\"service\").");
    }
    DevContainerState placeholder;
    placeholder.id = QString(kIdChars, u'0');
    if (!devContainerHost(config, placeholder).valid()) {
        return tr("The project cannot be used at %1 in the container. Set \"workspaceFolder\" in devcontainer.json to a full path "
                  "without hidden folders or special characters.").arg(config.workspaceFolder);
    }
    return {};
}

QStringList localVariables(const QByteArray& json) {
    static const QRegularExpression pattern(QStringLiteral(R"(\$\{(?:localEnv|env):([^:}"]+))"));
    QStringList names;
    for (auto it = pattern.globalMatch(QString::fromUtf8(json)); it.hasNext();) {
        names.append(it.next().captured(1));
    }
    names.removeDuplicates();
    return names;
}

QStringList hiddenValues(const QStringList& names, const QProcessEnvironment& environment) {
    static const QStringList known{"USER", "USERNAME", "LOGNAME", "HOSTNAME", "COMPUTERNAME", "DISPLAY", "WAYLAND_DISPLAY", "LANG", "TERM", "PWD"};
    QStringList values;
    for (const QString& name : names) {
        // 太短的值（1、true）遮了只會弄亂輸出 / Hiding very short values such as 1 or true would only garble the output.
        const QString value = environment.value(name);
        if (value.size() >= kMinHiddenChars && !containerClientVariable(name) && !known.contains(name, Qt::CaseInsensitive)) {
            values.append(value);
        }
    }
    return values;
}

QByteArray fileBytes(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(kMaxConfigBytes + 1) : QByteArray();
}

QStringList labels(const DevContainerConfig& config) {
    return {QStringLiteral("%1=%2").arg(QLatin1String(kDevContainerLabel), config.id),
            QStringLiteral("%1=%2").arg(QLatin1String(kDevContainerFingerprint), config.fingerprint)};
}

// Compose 會展開「$」/ Compose expands "$".
QString composeText(QString text) {
    return text.replace(u'$', QStringLiteral("$$"));
}

QJsonObject composeMount(const QString& mount, QJsonObject& volumes) {
    QJsonObject result;
    for (const QString& field : mount.split(u',')) {
        const QString key = field.section(u'=', 0, 0).trimmed();
        const QString value = field.section(u'=', 1);
        if (key == QLatin1String("type")) {
            result.insert("type", value);
        } else if (key == QLatin1String("source") || key == QLatin1String("src")) {
            result.insert("source", composeText(value));
        } else if (key == QLatin1String("target") || key == QLatin1String("dst") || key == QLatin1String("destination")) {
            result.insert("target", composeText(value));
        } else if (key == QLatin1String("readonly") || key == QLatin1String("ro")) {
            result.insert("read_only", value != QLatin1String("false"));
        }
    }
    if (!result.contains("type")) {
        result.insert("type", "volume");
    }
    if (const QString source = result.value("source").toString(); result.value("type") == QLatin1String("volume") && !source.isEmpty()) {
        // 固定名稱，和 docker run 的磁碟區是同一個 / A fixed name, so that it is the same volume docker run would use.
        volumes.insert(source, QJsonObject{{"name", source}});
    }
    return result;
}

QString resolvedContainerEnv(const QString& text, const QMap<QString, QString>& environment) {
    static const QRegularExpression pattern(QStringLiteral(R"(\$\{containerEnv:([^:}]+)(?::([^}]*))?\})"));
    QString result;
    qsizetype last = 0;
    for (auto it = pattern.globalMatch(text); it.hasNext();) {
        const auto match = it.next();
        result += QStringView(text).mid(last, match.capturedStart() - last);
        result += environment.value(match.captured(1), match.captured(2));
        last = match.capturedEnd();
    }
    return result + QStringView(text).mid(last);
}

QString metadataUser(const QString& label) {
    const QJsonDocument document = QJsonDocument::fromJson(label.toUtf8());
    const QJsonArray entries = document.isArray() ? document.array() : QJsonArray{document.object()};
    QString user;
    for (const auto& entry : entries) {
        user = entry.toObject().value("remoteUser").toString(user);
    }
    return user;
}

}  // namespace

QByteArray strictJson(const QByteArray& jsonc) {
    QByteArray result;
    result.reserve(jsonc.size());
    qsizetype comma = -1;
    for (qsizetype i = 0; i < jsonc.size(); ++i) {
        const char c = jsonc.at(i);
        const char next = i + 1 < jsonc.size() ? jsonc.at(i + 1) : '\0';
        if (c == '"') {
            const qsizetype start = i++;
            while (i < jsonc.size() && jsonc.at(i) != '"') {
                i += jsonc.at(i) == '\\' ? 2 : 1;
            }
            result += jsonc.mid(start, i - start + 1);
            comma = -1;
        } else if (c == '/' && next == '/') {
            const qsizetype end = jsonc.indexOf('\n', i);
            i = (end < 0 ? jsonc.size() : end) - 1;
        } else if (c == '/' && next == '*') {
            const qsizetype end = jsonc.indexOf("*/", i + 2);
            i = end < 0 ? jsonc.size() : end + 1;
        } else {
            if ((c == '}' || c == ']') && comma >= 0) {
                result[comma] = ' ';
            }
            if (c == ',') {
                comma = result.size();
            } else if (!QChar::isSpace(static_cast<uchar>(c))) {
                comma = -1;
            }
            result += c;
        }
    }
    return result;
}

QStringList findDevContainers(const QString& project) {
    QStringList result;
    const QDir root(project);
    const auto add = [&result](const QString& path) {
        if (QFileInfo(path).isFile()) {
            result.append(path);
        }
    };
    add(root.filePath(QStringLiteral(".devcontainer/devcontainer.json")));
    add(root.filePath(QStringLiteral(".devcontainer.json")));
    const QDir folder(root.filePath(QStringLiteral(".devcontainer")));
    for (const QString& name : folder.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name)) {
        add(folder.filePath(name + QStringLiteral("/devcontainer.json")));
    }
    return result;
}

DevContainerConfig parseDevContainer(const QByteArray& json, const QString& project, const QString& file,
                                     const QProcessEnvironment& environment) {
    DevContainerConfig config;
    config.project = QDir::cleanPath(project);
    config.file = QDir::cleanPath(file);
    const QByteArray key = (pathKey(config.project) + u'\n' + QDir(config.project).relativeFilePath(config.file)).toUtf8();
    config.id = QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex().left(kIdChars));
    QJsonParseError problem;
    const QJsonDocument document = QJsonDocument::fromJson(strictJson(json), &problem);
    if (json.size() > kMaxConfigBytes || !document.isObject()) {
        config.error = tr("Could not read %1: %2").arg(QDir::toNativeSeparators(config.file), problem.errorString());
        return config;
    }
    Variables values{config.project, {}, config.id, &environment};
    const bool compose = document.object().contains("dockerComposeFile");
    const QString standard = compose ? QStringLiteral("/") : QStringLiteral("/workspaces/") + lastPart(config.project);
    values.workspace = QDir::cleanPath(substituted(document.object().value("workspaceFolder").toString(standard), values));
    config.workspaceFolder = values.workspace;
    const QJsonObject object = substituted(QJsonValue(document.object()), values).toObject();
    readSource(object, QFileInfo(config.file).absolutePath(), config);
    readContainer(object, config);
    config.fingerprint = QString::fromLatin1(QCryptographicHash::hash(json, QCryptographicHash::Sha256).toHex());
    config.localVariables = localVariables(strictJson(json));
    config.hiddenValues = hiddenValues(config.localVariables, environment);
    config.error = problemWith(config);
    return config;
}

DevContainerConfig readDevContainer(const QString& project, const QString& file, const QProcessEnvironment& environment) {
    DevContainerConfig config = parseDevContainer(fileBytes(file), project, file, environment);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(config.fingerprint.toLatin1());
    for (const QString& path : QStringList{config.dockerfile} + config.composeFiles) {
        if (!path.isEmpty()) {
            if (config.error.isEmpty() && !QFileInfo(path).isFile()) {
                config.error = tr("devcontainer.json refers to %1, which does not exist.").arg(QDir::toNativeSeparators(path));
            }
            hash.addData(fileBytes(path));
        }
    }
    config.fingerprint = QString::fromLatin1(hash.result().toHex());
    return config;
}

QString devContainerImage(const DevContainerConfig& config) {
    return config.dockerfile.isEmpty() ? config.image : QStringLiteral("jeditor-devcontainer:") + config.id;
}

QStringList devContainerBuildArguments(const DevContainerConfig& config, QProcessEnvironment& environment) {
    QStringList arguments{QStringLiteral("build"), QStringLiteral("-f"), QDir::toNativeSeparators(config.dockerfile),
                          QStringLiteral("-t"), devContainerImage(config)};
    if (!config.target.isEmpty()) {
        arguments << QStringLiteral("--target") << config.target;
    }
    arguments += passContainerVariables(QStringLiteral("--build-arg"), config.buildArgs, environment);
    return arguments + config.buildOptions + QStringList{QDir::toNativeSeparators(config.context)};
}

QStringList devContainerRunArguments(const DevContainerConfig& config, QProcessEnvironment& environment) {
    QStringList arguments{QStringLiteral("run"), QStringLiteral("-d")};
    for (const QString& label : labels(config)) {
        arguments << QStringLiteral("--label") << label;
    }
    const QString mount = QStringList{QStringLiteral("type=bind"),
                                      mountField(QStringLiteral("source"), QDir::toNativeSeparators(config.project)),
                                      mountField(QStringLiteral("target"), config.workspaceFolder)}.join(u',');
    for (const QString& item : QStringList{config.workspaceMount.isEmpty() ? mount : config.workspaceMount} + config.mounts) {
        arguments << QStringLiteral("--mount") << item;
    }
    for (const QString& port : config.publish) {
        arguments << QStringLiteral("-p") << port;
    }
    if (!config.containerUser.isEmpty()) {
        arguments << QStringLiteral("-u") << config.containerUser;
    }
    if (config.init) {
        arguments << QStringLiteral("--init");
    }
    if (config.privileged) {
        arguments << QStringLiteral("--privileged");
    }
    for (const QString& capability : config.capAdd) {
        arguments << QStringLiteral("--cap-add") << capability;
    }
    for (const QString& option : config.securityOpt) {
        arguments << QStringLiteral("--security-opt") << option;
    }
    arguments += passContainerVariables(QStringLiteral("-e"), config.containerEnv, environment) + config.runArgs;
    if (!config.overrideCommand) {
        return arguments + QStringList{devContainerImage(config)};
    }
    return arguments + QStringList{QStringLiteral("--entrypoint"), QStringLiteral("/bin/sh"), devContainerImage(config),
                                   QStringLiteral("-c"), QLatin1String(kKeepAlive)};
}

QString devContainerComposeProject(const DevContainerConfig& config) {
    static const QRegularExpression other(QStringLiteral("[^a-z0-9_-]+"));
    static const QRegularExpression start(QStringLiteral("\\A[^a-z0-9]+"));
    const QString name = lastPart(config.project).toLower().remove(other).remove(start).left(kMaxNameChars);
    // 加上識別碼：同名資料夾的兩個專案共用名稱時，Compose 會換掉另一個專案的容器
    // The id is added because two projects in folders of the same name would share the name, and Compose would then replace
    // the other project's containers.
    return (name.isEmpty() ? QStringLiteral("project") : name) + QStringLiteral("_devcontainer_") + config.id.left(kProjectIdChars);
}

QStringList devContainerComposeArguments(const DevContainerConfig& config, const QString& overrideFile, bool build) {
    QStringList arguments{QStringLiteral("compose"), QStringLiteral("-p"), devContainerComposeProject(config)};
    for (const QString& file : config.composeFiles + QStringList{overrideFile}) {
        arguments << QStringLiteral("-f") << QDir::toNativeSeparators(file);
    }
    arguments << QStringLiteral("up") << QStringLiteral("-d");
    if (build) {
        arguments << QStringLiteral("--build");
    }
    // 沒有指定 runServices 就全部啟動 / Without runServices every service starts.
    if (!config.runServices.isEmpty()) {
        arguments += config.runServices;
        if (!config.runServices.contains(config.service)) {
            arguments.append(config.service);
        }
    }
    return arguments;
}

QByteArray devContainerComposeOverride(const DevContainerConfig& config, QProcessEnvironment& environment) {
    QJsonObject volumes;
    QJsonArray mounts;
    for (const QString& mount : config.mounts) {
        mounts.append(composeMount(mount, volumes));
    }
    QJsonArray variables;
    for (const QString& item : passContainerVariables({}, config.containerEnv, environment)) {
        variables.append(composeText(item));
    }
    QJsonObject service{{"labels", QJsonArray::fromStringList(labels(config))}};
    const auto add = [&service](const char* key, const QJsonArray& value) {
        if (!value.isEmpty()) {
            service.insert(QLatin1String(key), value);
        }
    };
    add("volumes", mounts);
    add("environment", variables);
    add("cap_add", QJsonArray::fromStringList(config.capAdd));
    add("security_opt", QJsonArray::fromStringList(config.securityOpt));
    if (!config.containerUser.isEmpty()) {
        service.insert("user", config.containerUser);
    }
    if (config.init) {
        service.insert("init", true);
    }
    if (config.privileged) {
        service.insert("privileged", true);
    }
    if (config.overrideCommand) {
        service.insert("entrypoint", QJsonArray{"/bin/sh", "-c", composeText(QLatin1String(kKeepAlive))});
        service.insert("command", QJsonArray());
    }
    QJsonObject root{{"services", QJsonObject{{config.service, service}}}};
    if (!volumes.isEmpty()) {
        root.insert("volumes", volumes);
    }
    return QJsonDocument(root).toJson();
}

QStringList devContainerCliArguments(const DevContainerConfig& config, const QString& engine) {
    QStringList arguments{QStringLiteral("up"), QStringLiteral("--workspace-folder"), QDir::toNativeSeparators(config.project),
                          QStringLiteral("--config"), QDir::toNativeSeparators(config.file),
                          // 掛載的一律是開啟的專案，不是外層的 Git 倉庫 / Mount the opened project, never the enclosing repository.
                          QStringLiteral("--mount-workspace-git-root"), QStringLiteral("false"),
                          QStringLiteral("--docker-path"), QDir::toNativeSeparators(engine)};
    for (const QString& label : labels(config)) {
        arguments << QStringLiteral("--id-label") << label;
    }
    return arguments;
}

QStringList devContainerSummary(const DevContainerConfig& config) {
    QStringList lines;
    if (!config.composeFiles.isEmpty()) {
        QStringList files;
        for (const QString& file : config.composeFiles) {
            files.append(QDir::toNativeSeparators(file));
        }
        lines.append(tr("Compose service: %1 (%2)").arg(config.service, files.join(QStringLiteral(", "))));
    } else if (!config.dockerfile.isEmpty()) {
        lines.append(tr("Built from: %1").arg(QDir::toNativeSeparators(config.dockerfile)));
    } else {
        lines.append(tr("Image: %1").arg(config.image));
    }
    if (config.features) {
        lines.append(tr("Features: %1").arg(config.featureNames.join(QStringLiteral(", "))));
    }
    QStringList inside;
    for (const QStringList& command : config.createCommands + config.startCommands + config.attachCommands) {
        inside.append(commandText(command));
    }
    if (!inside.isEmpty()) {
        lines.append(tr("Runs in the container: %1").arg(inside.join(QStringLiteral("; "))));
    }
    if (const QStringList mounts = config.mounts + (config.workspaceMount.isEmpty() ? QStringList() : QStringList{config.workspaceMount});
        !mounts.isEmpty()) {
        lines.append(tr("Also reaches: %1").arg(mounts.join(QStringLiteral("; "))));
    }
    QStringList options = config.buildOptions + config.runArgs + config.capAdd + config.securityOpt;
    if (config.privileged) {
        options.prepend(QStringLiteral("--privileged"));
    }
    if (!options.isEmpty()) {
        lines.append(tr("Container options: %1").arg(options.join(u' ')));
    }
    if (!config.localVariables.isEmpty()) {
        lines.append(tr("Receives these variables of this computer: %1").arg(config.localVariables.join(QStringLiteral(", "))));
    }
    if (!config.hostCommand.isEmpty()) {
        lines.append(config.features ? tr("Runs on this computer, outside the container: %1").arg(config.hostCommand)
                                     : tr("Not run, because it is meant for this computer: %1").arg(config.hostCommand));
    }
    // 變數名稱已經列出來了，值不顯示 / The names of the variables are listed; their values are not shown.
    return withoutValues(lines.join(u'\n'), config.hiddenValues).split(u'\n');
}

QStringList devContainerListArguments(const DevContainerConfig& config) {
    return {QStringLiteral("ps"), QStringLiteral("-a"), QStringLiteral("-q"), QStringLiteral("--no-trunc"),
            QStringLiteral("--filter"), QStringLiteral("label=") + labels(config).first()};
}

QStringList parseContainerIds(const QByteArray& output) {
    QStringList result;
    for (const QByteArray& line : output.split('\n')) {
        if (const QString id = QString::fromLatin1(line.trimmed()); validDockerId(id)) {
            result.append(id);
        }
    }
    return result;
}

std::optional<DevContainerState> parseDevContainerState(const QByteArray& output) {
    const QJsonObject json = QJsonDocument::fromJson(output).array().first().toObject();
    const QJsonObject config = json.value("Config").toObject();
    const QJsonObject labels = config.value("Labels").toObject();
    DevContainerState state;
    state.id = json.value("Id").toString();
    if (!validDockerId(state.id)) {
        return std::nullopt;
    }
    state.running = json.value("State").toObject().value("Running").toBool();
    state.fingerprint = labels.value(QLatin1String(kDevContainerFingerprint)).toString();
    state.metadataUser = metadataUser(labels.value("devcontainer.metadata").toString());
    for (const auto& entry : config.value("Env").toArray()) {
        const QString text = entry.toString();
        state.environment.insert(text.section(u'=', 0, 0), text.section(u'=', 1));
    }
    const QJsonObject ports = json.value("NetworkSettings").toObject().value("Ports").toObject();
    for (auto it = ports.begin(); it != ports.end(); ++it) {
        const QString inside = it.key().section(u'/', 0, 0);
        for (const auto& binding : it->toArray()) {
            if (binding.toObject().value("HostPort").toString() == inside && !state.ports.contains(inside.toInt())) {
                state.ports.append(inside.toInt());
            }
        }
    }
    return state;
}

RemoteHost devContainerHost(const DevContainerConfig& config, const DevContainerState& state) {
    RemoteHost host;
    host.kind = RemoteHost::Kind::Docker;
    host.name = QStringLiteral("Dev Container");
    host.address = state.id;
    host.project = config.project;
    host.root = config.workspaceFolder;
    host.python = config.python.isEmpty() ? QStringLiteral("python3") : config.python;
    host.user = !config.remoteUser.isEmpty() ? config.remoteUser : state.metadataUser;
    host.shared = true;
    for (auto it = config.remoteEnv.begin(); it != config.remoteEnv.end(); ++it) {
        host.environment.insert(it.key(), resolvedContainerEnv(it.value(), state.environment));
    }
    return host;
}

}  // namespace je
