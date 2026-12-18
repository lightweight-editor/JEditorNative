#include "core/DockerContainers.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <cstring>

namespace je {

namespace {

constexpr qsizetype kMaxLineBytes = 64 * 1024;
constexpr qsizetype kMaxFieldChars = 4096;
constexpr char kComposeLabel[] = "com.docker.compose.project=";

std::optional<QString> textField(const QJsonObject& object, const char* key, bool required) {
    const QJsonValue value = object.value(QLatin1String(key));
    if (value.isUndefined() && !required) {
        return QString();
    }
    if (!value.isString() || value.toString().size() > kMaxFieldChars) {
        return {};
    }
    return value.toString();
}

std::optional<QJsonObject> lineObject(const QByteArray& line) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(line, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return {};
    }
    return document.object();
}

// Labels 是 "k=v,k2=v2" 的字串；只取 Compose 專案 / Labels is a "k=v,k2=v2" string. Only the Compose project is read.
QString composeProject(const QString& labels) {
    for (const QString& label : labels.split(u',')) {
        if (label.startsWith(QLatin1String(kComposeLabel))) {
            const QString project = label.mid(static_cast<qsizetype>(std::strlen(kComposeLabel)));
            return validComposeProject(project) ? project : QString();
        }
    }
    return {};
}

std::optional<DockerContainer> parseContainer(const QJsonObject& object) {
    const auto id = textField(object, "ID", true);
    const auto name = textField(object, "Names", true);
    const auto image = textField(object, "Image", true);
    const auto state = textField(object, "State", false);
    const auto status = textField(object, "Status", true);
    const auto ports = textField(object, "Ports", false);
    const auto labels = textField(object, "Labels", false);
    if (!id || !name || !image || !state || !status || !ports || !labels || !validDockerId(*id)) {
        return {};
    }
    // 舊版 Docker 沒有 State：由 Status 的 "Up …" 判斷 / Older Docker has no State: infer it from Status ("Up …").
    const QString effective = !state->isEmpty() ? *state
                              : status->startsWith(QLatin1String("Up")) ? QStringLiteral("running")
                                                                        : QStringLiteral("exited");
    return DockerContainer{*id, *name, *image, effective, *status, *ports, composeProject(*labels)};
}

std::optional<DockerImage> parseImage(const QJsonObject& object) {
    const auto id = textField(object, "ID", true);
    const auto repository = textField(object, "Repository", true);
    const auto tag = textField(object, "Tag", true);
    const auto created = textField(object, "CreatedSince", false);
    const auto size = textField(object, "Size", false);
    if (!id || !repository || !tag || !created || !size || !validDockerImageId(*id)) {
        return {};
    }
    return DockerImage{*id, *repository, *tag, *created, *size};
}

std::optional<DockerResource> parseVolume(const QJsonObject& object) {
    const auto name = textField(object, "Name", true);
    const auto driver = textField(object, "Driver", false);
    const auto scope = textField(object, "Scope", false);
    if (!name || !driver || !scope || !validDockerVolume(*name)) {
        return {};
    }
    return DockerResource{*name, *name, *driver, *scope};
}

std::optional<DockerResource> parseNetwork(const QJsonObject& object) {
    const auto id = textField(object, "ID", true);
    const auto name = textField(object, "Name", true);
    const auto driver = textField(object, "Driver", false);
    const auto scope = textField(object, "Scope", false);
    if (!id || !name || !driver || !scope || !validDockerId(*id)) {
        return {};
    }
    return DockerResource{*id, *name, *driver, *scope};
}

// 每行一個 JSON 物件；任何一行不符就整份拒絕 / One JSON object per line; any unexpected line rejects the whole output.
template <typename Item, typename Parse>
std::optional<QList<Item>> parseLines(const QByteArray& output, Parse parse) {
    if (output.size() > kMaxDockerListBytes) {
        return {};
    }
    QList<Item> items;
    for (const QByteArray& raw : output.split('\n')) {
        const QByteArray line = raw.trimmed();
        if (line.isEmpty()) {
            continue;
        }
        const auto object = line.size() <= kMaxLineBytes ? lineObject(line) : std::nullopt;
        const auto item = object ? parse(*object) : std::nullopt;
        if (!item) {
            return {};
        }
        if (items.size() < kMaxDockerContainers) {
            items.append(*item);
        }
    }
    return items;
}

}  // namespace

QStringList dockerListArguments() {
    return {QStringLiteral("ps"), QStringLiteral("--all"), QStringLiteral("--no-trunc"), QStringLiteral("--format"),
            QStringLiteral("{{json .}}")};
}

std::optional<QList<DockerContainer>> parseDockerContainers(const QByteArray& output) {
    return parseLines<DockerContainer>(output, parseContainer);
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

QStringList dockerImageListArguments() {
    return {QStringLiteral("images"), QStringLiteral("--no-trunc"), QStringLiteral("--format"), QStringLiteral("{{json .}}")};
}

std::optional<QList<DockerImage>> parseDockerImages(const QByteArray& output) {
    return parseLines<DockerImage>(output, parseImage);
}

bool validDockerImageId(const QString& id) {
    static const QRegularExpression pattern(QStringLiteral("^sha256:[0-9a-f]{64}$"));
    return pattern.match(id).hasMatch();
}

QStringList dockerRemoveImageArguments(const QString& id) {
    return validDockerImageId(id) ? QStringList{QStringLiteral("rmi"), id} : QStringList();
}

QStringList dockerVolumeListArguments() {
    return {QStringLiteral("volume"), QStringLiteral("ls"), QStringLiteral("--format"), QStringLiteral("{{json .}}")};
}

std::optional<QList<DockerResource>> parseDockerVolumes(const QByteArray& output) {
    return parseLines<DockerResource>(output, parseVolume);
}

bool validDockerVolume(const QString& name) {
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_.-]{0,254}$"));
    return pattern.match(name).hasMatch();
}

QStringList dockerRemoveVolumeArguments(const QString& name) {
    return validDockerVolume(name) ? QStringList{QStringLiteral("volume"), QStringLiteral("rm"), name} : QStringList();
}

QStringList dockerNetworkListArguments() {
    return {QStringLiteral("network"), QStringLiteral("ls"), QStringLiteral("--no-trunc"), QStringLiteral("--format"),
            QStringLiteral("{{json .}}")};
}

std::optional<QList<DockerResource>> parseDockerNetworks(const QByteArray& output) {
    return parseLines<DockerResource>(output, parseNetwork);
}

bool builtInDockerNetwork(const QString& name) {
    return name == QLatin1String("bridge") || name == QLatin1String("host") || name == QLatin1String("none");
}

QStringList dockerRemoveNetworkArguments(const QString& id) {
    return validDockerId(id) ? QStringList{QStringLiteral("network"), QStringLiteral("rm"), id} : QStringList();
}

}  // namespace je
