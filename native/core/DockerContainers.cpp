#include "core/DockerContainers.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace je {

namespace {

constexpr qsizetype kMaxLineBytes = 64 * 1024;
constexpr qsizetype kMaxFieldChars = 4096;
constexpr int kSizePrecision = 1;
constexpr int kSinglePort = 1;
constexpr char kNoTag[] = "<none>";
constexpr char kImagePrefix[] = "sha256:";
// Docker Compose 的標籤；podman-compose 另外寫自己的 / Docker Compose's label; podman-compose also writes its own.
constexpr const char* kComposeLabels[] = {"com.docker.compose.project", "io.podman.compose.project"};

// 第一個存在的鍵：Docker 與 Podman 對同一欄位的拼法不同 / The first key present: Docker and Podman spell some fields differently.
QJsonValue field(const QJsonObject& object, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        const QJsonValue value = object.value(QLatin1String(key));
        if (!value.isUndefined()) {
            return value;
        }
    }
    return QJsonValue(QJsonValue::Undefined);
}

// Podman 以 null 表示空的選填欄位 / Podman writes null for an empty optional field.
std::optional<QString> text(const QJsonValue& value, bool required) {
    if ((value.isUndefined() || value.isNull()) && !required) {
        return QString();
    }
    if (!value.isString() || value.toString().size() > kMaxFieldChars) {
        return {};
    }
    return value.toString();
}

std::optional<QString> textField(const QJsonObject& object, std::initializer_list<const char*> keys, bool required) {
    return text(field(object, keys), required);
}

// Docker 的 Names 是字串，Podman 的是陣列 / Docker's Names is a string, Podman's an array.
std::optional<QString> nameField(const QJsonValue& value) {
    if (!value.isArray()) {
        return text(value, true);
    }
    const QJsonArray names = value.toArray();
    return names.isEmpty() ? std::nullopt : text(names.first(), true);
}

// Labels 在 Docker 是 "k=v,k2=v2" 字串，在 Podman 是物件；只取 Compose 專案。
// Labels is a "k=v,k2=v2" string in Docker and an object in Podman. Only the Compose project is read.
std::optional<QString> composeField(const QJsonValue& value) {
    QString project;
    if (value.isObject()) {
        const QJsonObject labels = value.toObject();
        for (const char* key : kComposeLabels) {
            project = project.isEmpty() ? labels.value(QLatin1String(key)).toString() : project;
        }
        return validComposeProject(project) ? project : QString();
    }
    const auto labels = text(value, false);
    if (!labels) {
        return {};
    }
    for (const QString& label : labels->split(u',')) {
        for (const char* key : kComposeLabels) {
            const QString prefix = QString(QLatin1String(key)) + u'=';
            project = project.isEmpty() && label.startsWith(prefix) ? label.mid(prefix.size()) : project;
        }
    }
    return validComposeProject(project) ? project : QString();
}

// Podman 的連接埠物件寫成和 docker ps 一樣的 "ip:主機->容器/協定"；舊版用 camelCase 鍵。
// A Podman port object is written like docker ps, "ip:host->container/protocol". Older versions use camelCase keys.
QString portText(const QJsonObject& port) {
    const int container = field(port, {"container_port", "containerPort"}).toInt();
    const int host = field(port, {"host_port", "hostPort"}).toInt();
    const int range = std::max(kSinglePort, port.value(QLatin1String("range")).toInt(kSinglePort));
    const QString protocol = port.value(QLatin1String("protocol")).toString(QStringLiteral("tcp"));
    const QString ip = field(port, {"host_ip", "hostIP"}).toString();
    const auto span = [range](int first) {
        return range > kSinglePort ? QStringLiteral("%1-%2").arg(first).arg(first + range - 1) : QString::number(first);
    };
    const QString inside = span(container) + u'/' + protocol;
    if (host <= 0) {
        return inside;
    }
    return (ip.isEmpty() ? QString() : ip + u':') + span(host) + QStringLiteral("->") + inside;
}

std::optional<QString> portsField(const QJsonValue& value) {
    if (!value.isArray()) {
        return text(value, false);
    }
    QStringList ports;
    for (const QJsonValue& entry : value.toArray()) {
        if (!entry.isObject()) {
            return {};
        }
        ports.append(portText(entry.toObject()));
    }
    const QString joined = ports.join(QStringLiteral(", "));
    return joined.size() > kMaxFieldChars ? std::nullopt : std::optional<QString>(joined);
}

bool parseContainer(const QJsonObject& object, QList<DockerContainer>& out) {
    const auto id = textField(object, {"ID", "Id"}, true);
    const auto name = nameField(object.value(QLatin1String("Names")));
    const auto image = textField(object, {"Image"}, true);
    const auto state = textField(object, {"State"}, false);
    const auto status = textField(object, {"Status"}, false);
    const auto ports = portsField(object.value(QLatin1String("Ports")));
    const auto compose = composeField(object.value(QLatin1String("Labels")));
    if (!id || !name || !image || !state || !status || !ports || !compose || !validDockerId(*id)
        || (state->isEmpty() && status->isEmpty())) {
        return false;
    }
    // 舊版 Docker 沒有 State：由 Status 的 "Up …" 判斷；Podman 的 Status 可能空白
    // Older Docker has no State, so infer it from Status ("Up …"); Podman's Status may be empty.
    const QString effective = !state->isEmpty() ? *state
                              : status->startsWith(QLatin1String("Up")) ? QStringLiteral("running")
                                                                        : QStringLiteral("exited");
    out.append(DockerContainer{*id, *name, *image, effective, status->isEmpty() ? effective : *status, *ports, *compose});
    return true;
}

// Docker 的 ID 帶 "sha256:"，Podman 的沒有 / Docker's ID carries "sha256:", Podman's does not.
std::optional<QString> imageId(const QJsonValue& value) {
    static const QRegularExpression bare(QStringLiteral("^[0-9a-f]{64}$"));
    const auto id = text(value, true);
    if (!id) {
        return {};
    }
    const QString full = bare.match(*id).hasMatch() ? QString(QLatin1String(kImagePrefix)) + *id : *id;
    return validDockerImageId(full) ? std::optional<QString>(full) : std::nullopt;
}

// Docker 給 CreatedSince 字串；Podman 給 Created 紀元秒數 / Docker gives a CreatedSince string, Podman epoch seconds in Created.
std::optional<QString> createdField(const QJsonObject& object) {
    const QJsonValue since = object.value(QLatin1String("CreatedSince"));
    if (!since.isUndefined()) {
        return text(since, false);
    }
    const QJsonValue created = object.value(QLatin1String("Created"));
    if (created.isDouble()) {
        const qint64 seconds = created.toInteger(-1);
        return seconds > 0 ? QDateTime::fromSecsSinceEpoch(seconds).toString(QStringLiteral("yyyy-MM-dd HH:mm")) : QString();
    }
    return textField(object, {"CreatedAt"}, false);
}

// Docker 的大小是 "180MB" 字串，Podman 的是位元組數 / Docker's size is a "180MB" string, Podman's a byte count.
std::optional<QString> sizeField(const QJsonValue& value) {
    if (!value.isDouble()) {
        return text(value, false);
    }
    const qint64 bytes = value.toInteger(-1);
    return bytes >= 0 ? QLocale::c().formattedDataSize(bytes, kSizePrecision, QLocale::DataSizeSIFormat) : QString();
}

// "registry:5000/app:1.0" → ("registry:5000/app", "1.0")；冒號在最後一個斜線之前就沒有標籤。
// A colon before the last slash belongs to the registry, so such a reference has no tag.
std::pair<QString, QString> splitReference(const QString& reference) {
    const qsizetype colon = reference.lastIndexOf(u':');
    if (colon > reference.lastIndexOf(u'/')) {
        return {reference.left(colon), reference.mid(colon + 1)};
    }
    return {reference, QLatin1String(kNoTag)};
}

// Docker 一列一個 Repository／Tag；Podman 一筆有 RepoTags 陣列，懸置映像為 null。
// Docker has one Repository and Tag per row; Podman has a RepoTags array, null for a dangling image.
std::optional<QList<std::pair<QString, QString>>> imageTags(const QJsonObject& object) {
    if (object.contains(QLatin1String("Repository"))) {
        const auto repository = textField(object, {"Repository"}, true);
        const auto tag = textField(object, {"Tag"}, true);
        if (!repository || !tag) {
            return {};
        }
        return QList<std::pair<QString, QString>>{{*repository, *tag}};
    }
    const QJsonValue tags = field(object, {"RepoTags", "Names"});
    if (!tags.isArray() && !tags.isUndefined() && !tags.isNull()) {
        return {};
    }
    QList<std::pair<QString, QString>> result;
    for (const QJsonValue& tag : tags.toArray()) {
        const auto reference = text(tag, true);
        if (!reference) {
            return {};
        }
        result.append(splitReference(*reference));
    }
    if (result.isEmpty()) {
        result.append(std::pair<QString, QString>(QLatin1String(kNoTag), QLatin1String(kNoTag)));
    }
    return result;
}

bool parseImage(const QJsonObject& object, QList<DockerImage>& out) {
    const auto id = imageId(field(object, {"ID", "Id"}));
    const auto tags = imageTags(object);
    const auto created = createdField(object);
    const auto size = sizeField(object.value(QLatin1String("Size")));
    if (!id || !tags || !created || !size) {
        return false;
    }
    for (const auto& [repository, tag] : *tags) {
        out.append(DockerImage{*id, repository, tag, *created, *size});
    }
    return true;
}

bool parseVolume(const QJsonObject& object, QList<DockerResource>& out) {
    const auto name = textField(object, {"Name", "name"}, true);
    const auto driver = textField(object, {"Driver", "driver"}, false);
    const auto scope = textField(object, {"Scope", "scope"}, false);
    if (!name || !driver || !scope || !validDockerVolume(*name)) {
        return false;
    }
    out.append(DockerResource{*name, *name, *driver, *scope});
    return true;
}

// Podman 4 的網路鍵是小寫（netavark）/ Podman 4 networks use lower-case keys (netavark).
bool parseNetwork(const QJsonObject& object, QList<DockerResource>& out) {
    const auto id = textField(object, {"ID", "Id", "id"}, false);
    const auto name = textField(object, {"Name", "name"}, true);
    const auto driver = textField(object, {"Driver", "driver"}, false);
    const auto scope = textField(object, {"Scope", "scope"}, false);
    if (!id || !name || !driver || !scope || (!id->isEmpty() && !validDockerId(*id))) {
        return false;
    }
    out.append(DockerResource{*id, *name, *driver, *scope});
    return true;
}

std::optional<QList<QJsonObject>> arrayObjects(const QByteArray& output) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(output, &error);
    if (error.error != QJsonParseError::NoError || !document.isArray()) {
        return {};
    }
    QList<QJsonObject> objects;
    for (const QJsonValue& entry : document.array()) {
        if (!entry.isObject()) {
            return {};
        }
        objects.append(entry.toObject());
    }
    return objects;
}

// 一個 JSON 陣列（podman --format json）或每行一個物件（docker --format "{{json .}}"）。
// One JSON array (podman --format json) or one object per line (docker --format "{{json .}}").
std::optional<QList<QJsonObject>> jsonObjects(const QByteArray& output) {
    const QByteArray trimmed = output.trimmed();
    if (trimmed.startsWith('[')) {
        return arrayObjects(trimmed);
    }
    QList<QJsonObject> objects;
    for (const QByteArray& raw : trimmed.split('\n')) {
        const QByteArray line = raw.trimmed();
        if (line.isEmpty()) {
            continue;
        }
        if (line.size() > kMaxLineBytes) {
            return {};
        }
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(line, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject()) {
            return {};
        }
        objects.append(document.object());
    }
    return objects;
}

// 任何一筆不符就整份拒絕 / Any unexpected entry rejects the whole output.
template <typename Item, typename Parse>
std::optional<QList<Item>> parseOutput(const QByteArray& output, Parse parse) {
    if (output.size() > kMaxDockerListBytes) {
        return {};
    }
    const auto objects = jsonObjects(output);
    if (!objects) {
        return {};
    }
    QList<Item> items;
    for (const QJsonObject& object : *objects) {
        QList<Item> parsed;
        if (!parse(object, parsed)) {
            return {};
        }
        items.append(parsed.mid(0, std::max<qsizetype>(0, kMaxDockerContainers - items.size())));
    }
    return items;
}

QStringList listFormat(ContainerEngine engine) {
    return {QStringLiteral("--format"), engine == ContainerEngine::Podman ? QStringLiteral("json") : QStringLiteral("{{json .}}")};
}

}  // namespace

QString containerEngineKey(ContainerEngine engine) {
    switch (engine) {
    case ContainerEngine::Automatic: break;
    case ContainerEngine::Docker: return QStringLiteral("docker");
    case ContainerEngine::Podman: return QStringLiteral("podman");
    }
    return QStringLiteral("auto");
}

ContainerEngine containerEngineFromKey(const QString& key) {
    if (key == QLatin1String("docker")) {
        return ContainerEngine::Docker;
    }
    return key == QLatin1String("podman") ? ContainerEngine::Podman : ContainerEngine::Automatic;
}

QStringList containerEnginePrograms(ContainerEngine choice) {
    if (choice == ContainerEngine::Automatic) {
        return {containerEngineName(ContainerEngine::Docker), containerEngineName(ContainerEngine::Podman)};
    }
    return {containerEngineName(choice)};
}

ContainerEngine containerEngineForProgram(const QString& program) {
    const QString name = QFileInfo(program).completeBaseName();
    return name.startsWith(QLatin1String("podman"), Qt::CaseInsensitive) ? ContainerEngine::Podman : ContainerEngine::Docker;
}

QString containerEngineName(ContainerEngine engine) {
    return engine == ContainerEngine::Podman ? QStringLiteral("podman") : QStringLiteral("docker");
}

QString containerEngineDisplayName(ContainerEngine engine) {
    return engine == ContainerEngine::Podman ? QStringLiteral("Podman") : QStringLiteral("Docker");
}

QStringList dockerListArguments(ContainerEngine engine) {
    return QStringList{QStringLiteral("ps"), QStringLiteral("--all"), QStringLiteral("--no-trunc")} + listFormat(engine);
}

std::optional<QList<DockerContainer>> parseDockerContainers(const QByteArray& output) {
    return parseOutput<DockerContainer>(output, parseContainer);
}

bool validDockerId(const QString& id) {
    static const QRegularExpression pattern(QStringLiteral("^[0-9a-f]{12,64}$"));
    return pattern.match(id).hasMatch();
}
QStringList dockerActionArguments(DockerAction action, const QString& id) {
    if (!validDockerId(id)) {
        return {};
    }
    switch (action) {
    case DockerAction::Start: return {QStringLiteral("start"), id};
    case DockerAction::Stop: return {QStringLiteral("stop"), id};
    case DockerAction::Restart: return {QStringLiteral("restart"), id};
    case DockerAction::Logs:
        return {QStringLiteral("logs"), QStringLiteral("--tail"), QString::number(kDockerLogLines), QStringLiteral("--timestamps"), id};
    }
    return {};
}

bool validComposeProject(const QString& project) {
    static const QRegularExpression pattern(QStringLiteral("^[a-z0-9][a-z0-9_-]{0,62}$"));
    return pattern.match(project).hasMatch();
}

QStringList dockerComposeArguments(DockerAction action, const QString& project) {
    if (!validComposeProject(project)) {
        return {};
    }
    const QStringList prefix{QStringLiteral("compose"), QStringLiteral("-p"), project};
    switch (action) {
    case DockerAction::Start: return prefix + QStringList{QStringLiteral("start")};
    case DockerAction::Stop: return prefix + QStringList{QStringLiteral("stop")};
    case DockerAction::Restart: return prefix + QStringList{QStringLiteral("restart")};
    case DockerAction::Logs:
        return prefix + QStringList{QStringLiteral("logs"), QStringLiteral("--tail"), QString::number(kDockerLogLines),
                                    QStringLiteral("--timestamps")};
    }
    return {};
}

QString findComposeFile(const QString& projectRoot) {
    if (projectRoot.isEmpty()) {
        return {};
    }
    const QDir root(projectRoot);
    for (const char* name : {"compose.yaml", "compose.yml", "docker-compose.yaml", "docker-compose.yml"}) {
        const QFileInfo file(root.filePath(QLatin1String(name)));
        if (file.isFile() && !file.isSymLink()) {
            return file.absoluteFilePath();
        }
    }
    return {};
}

QStringList dockerComposeFileArguments(const QString& file, bool up) {
    const QString suffix = QFileInfo(file).suffix().toLower();
    if (!QDir::isAbsolutePath(file) || (suffix != QLatin1String("yml") && suffix != QLatin1String("yaml"))) {
        return {};
    }
    const QStringList prefix{QStringLiteral("compose"), QStringLiteral("-f"), QDir::toNativeSeparators(file)};
    return up ? prefix + QStringList{QStringLiteral("up"), QStringLiteral("-d")} : prefix + QStringList{QStringLiteral("down")};
}

QStringList dockerImageListArguments(ContainerEngine engine) {
    return QStringList{QStringLiteral("images"), QStringLiteral("--no-trunc")} + listFormat(engine);
}

std::optional<QList<DockerImage>> parseDockerImages(const QByteArray& output) {
    return parseOutput<DockerImage>(output, parseImage);
}

bool validDockerImageId(const QString& id) {
    static const QRegularExpression pattern(QStringLiteral("^sha256:[0-9a-f]{64}$"));
    return pattern.match(id).hasMatch();
}

QStringList dockerRemoveImageArguments(const QString& id, ContainerEngine engine) {
    if (!validDockerImageId(id)) {
        return {};
    }
    const qsizetype prefix = static_cast<qsizetype>(sizeof(kImagePrefix)) - 1;
    return {QStringLiteral("rmi"), engine == ContainerEngine::Podman ? id.mid(prefix) : id};
}

QStringList dockerVolumeListArguments(ContainerEngine engine) {
    return QStringList{QStringLiteral("volume"), QStringLiteral("ls")} + listFormat(engine);
}

std::optional<QList<DockerResource>> parseDockerVolumes(const QByteArray& output) {
    return parseOutput<DockerResource>(output, parseVolume);
}

bool validDockerVolume(const QString& name) {
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_.-]{0,254}$"));
    return pattern.match(name).hasMatch();
}

QStringList dockerRemoveVolumeArguments(const QString& name) {
    return validDockerVolume(name) ? QStringList{QStringLiteral("volume"), QStringLiteral("rm"), name} : QStringList();
}

QStringList dockerNetworkListArguments(ContainerEngine engine) {
    return QStringList{QStringLiteral("network"), QStringLiteral("ls"), QStringLiteral("--no-trunc")} + listFormat(engine);
}

std::optional<QList<DockerResource>> parseDockerNetworks(const QByteArray& output) {
    return parseOutput<DockerResource>(output, parseNetwork);
}

bool builtInDockerNetwork(const QString& name, ContainerEngine engine) {
    if (engine == ContainerEngine::Podman && name == QLatin1String("podman")) {
        return true;
    }
    return name == QLatin1String("bridge") || name == QLatin1String("host") || name == QLatin1String("none");
}

QStringList dockerRemoveNetworkArguments(const QString& id) {
    return validDockerId(id) ? QStringList{QStringLiteral("network"), QStringLiteral("rm"), id} : QStringList();
}

QProcessEnvironment localContainerEnvironment() {
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    for (const char* key : {"DOCKER_HOST", "DOCKER_CONTEXT", "DOCKER_CONFIG", "DOCKER_TLS_VERIFY", "DOCKER_CERT_PATH", "CONTAINER_HOST",
                            "CONTAINER_CONNECTION", "CONTAINER_SSHKEY"}) {
        environment.remove(QLatin1String(key));
    }
    return environment;
}

QStringList containerBaseArguments(ContainerEngine engine) {
    return engine == ContainerEngine::Podman ? QStringList() : QStringList{QStringLiteral("--context"), QStringLiteral("default")};
}

bool containerClientVariable(const QString& name) {
    static const QRegularExpression reserved(
        QStringLiteral(R"(\A(?:PATH|PATHEXT|HOME|HOMEDRIVE|HOMEPATH|USERPROFILE|APPDATA|LOCALAPPDATA|PROGRAMDATA|PROGRAMFILES.*|SYSTEMROOT)"
                       R"(|WINDIR|COMSPEC|TE?MP|TMPDIR|SHELL|LD_.*|DYLD_.*|XDG_.*|DBUS_.*|SSH_AUTH_SOCK|(?:HTTPS?|FTP|ALL|NO)_PROXY)"
                       R"(|DOCKER_.*|COMPOSE_.*|BUILDKIT_.*|BUILDX_.*|CONTAINERS?_.*|PODMAN_.*|REGISTRY_.*)\z)"),
        QRegularExpression::CaseInsensitiveOption);
    return reserved.match(name).hasMatch();
}

QStringList passContainerVariables(const QString& option, const QMap<QString, QString>& variables, QProcessEnvironment& environment) {
    QStringList arguments;
    for (auto it = variables.begin(); it != variables.end(); ++it) {
        if (!option.isEmpty()) {
            arguments.append(option);
        }
        if (containerClientVariable(it.key())) {
            arguments.append(it.key() + u'=' + it.value());
        } else {
            arguments.append(it.key());
            environment.insert(it.key(), it.value());
        }
    }
    return arguments;
}

}  // namespace je
