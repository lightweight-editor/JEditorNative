#include "core/DockerContainers.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace je {

namespace {

constexpr qsizetype kMaxLineBytes = 64 * 1024;
constexpr qsizetype kMaxFieldChars = 4096;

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

std::optional<DockerContainer> parseLine(const QByteArray& line) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(line, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return {};
    }
    const QJsonObject object = document.object();
    const auto id = textField(object, "ID", true);
    const auto name = textField(object, "Names", true);
    const auto image = textField(object, "Image", true);
    const auto state = textField(object, "State", false);
    const auto status = textField(object, "Status", true);
    const auto ports = textField(object, "Ports", false);
    if (!id || !name || !image || !state || !status || !ports || !validDockerId(*id)) {
        return {};
    }
    // 舊版 Docker 沒有 State：由 Status 的 "Up …" 判斷 / Older Docker has no State: infer it from Status ("Up …").
    const QString effective = !state->isEmpty() ? *state
                              : status->startsWith(QLatin1String("Up")) ? QStringLiteral("running")
                                                                        : QStringLiteral("exited");
    return DockerContainer{*id, *name, *image, effective, *status, *ports};
}

}  // namespace

QStringList dockerListArguments() {
    return {QStringLiteral("ps"), QStringLiteral("--all"), QStringLiteral("--no-trunc"), QStringLiteral("--format"),
            QStringLiteral("{{json .}}")};
}

std::optional<QList<DockerContainer>> parseDockerContainers(const QByteArray& output) {
    if (output.size() > kMaxDockerListBytes) {
        return {};
    }
    QList<DockerContainer> containers;
    for (const QByteArray& raw : output.split('\n')) {
        const QByteArray line = raw.trimmed();
        if (line.isEmpty()) {
            continue;
        }
        const auto container = line.size() <= kMaxLineBytes ? parseLine(line) : std::nullopt;
        if (!container) {
            return {};
        }
        if (containers.size() < kMaxDockerContainers) {
            containers.append(*container);
        }
    }
    return containers;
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

}  // namespace je
