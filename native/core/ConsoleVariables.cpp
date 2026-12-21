#include "core/ConsoleVariables.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

static QByteArray embeddedConsoleBridge() {
    static const QByteArray script = [] {
        Q_INIT_RESOURCE(console);
        QFile source(QStringLiteral(":/console/ConsoleBridge.py"));
        return source.open(QIODevice::ReadOnly) ? source.readAll() : QByteArray();
    }();
    return script;
}

namespace je {

namespace {

constexpr int kProtocol = 1;
constexpr qsizetype kMaxTextChars = 1000;
constexpr qsizetype kMaxEntries = 1000;
constexpr qsizetype kMaxPathDepth = 32;
constexpr qsizetype kMaxNumberDigits = 18;
constexpr int kMaxChildIndex = 100000;
constexpr qint64 kMaxFileBytes = 8 * 1024 * 1024;
constexpr char kSnapshotPrefix[] = "snapshot-";
constexpr char kChildrenPrefix[] = "children-";
constexpr char kRequestPrefix[] = "request-";
constexpr char kJsonSuffix[] = ".json";
// runpy 在自己的命名空間執行橋接，__main__ 裡不會多出任何名稱；橋接的路徑由 sys.argv 傳入，不必跳脫。
// runpy runs the bridge in its own namespace, so __main__ gains no names; the bridge's path arrives through
// sys.argv and needs no escaping.
constexpr char kBootstrap[] = "__import__('runpy').run_path(__import__('sys').argv[1], run_name='_jeditor_console')";

QString clippedText(const QJsonValue& value) {
    return value.toString().left(kMaxTextChars);
}

std::optional<QJsonObject> protocolObject(const QByteArray& json) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return std::nullopt;
    }
    QJsonObject object = document.object();
    if (object.value(QLatin1String("protocol")).toInt() != kProtocol) {
        return std::nullopt;
    }
    return object;
}

std::optional<ConsoleVariable> parseVariable(const QJsonValue& value) {
    const QJsonObject object = value.toObject();
    const QJsonValue name = object.value(QLatin1String("name"));
    const QJsonValue type = object.value(QLatin1String("type"));
    const QJsonValue text = object.value(QLatin1String("value"));
    if (!name.isString() || !type.isString() || !text.isString()) {
        return std::nullopt;
    }
    ConsoleVariable variable{clippedText(name), clippedText(type), clippedText(text),
                             object.value(QLatin1String("count")).toInteger(-1),
                             object.value(QLatin1String("expandable")).toBool()};
    variable.count = std::max<qint64>(variable.count, -1);
    return variable;
}

std::optional<QList<ConsoleVariable>> parseVariables(const QJsonValue& value) {
    if (!value.isArray() || value.toArray().size() > kMaxEntries) {
        return std::nullopt;
    }
    QList<ConsoleVariable> variables;
    for (const QJsonValue& entry : value.toArray()) {
        std::optional<ConsoleVariable> variable = parseVariable(entry);
        if (!variable) {
            return std::nullopt;
        }
        variables.append(std::move(*variable));
    }
    return variables;
}

std::optional<ConsoleVariablePath> parsePath(const QJsonValue& value) {
    const QJsonArray array = value.toArray();
    if (array.isEmpty() || array.size() > kMaxPathDepth || !array.first().isString()) {
        return std::nullopt;
    }
    ConsoleVariablePath path{array.first().toString(), {}};
    for (qsizetype index = 1; index < array.size(); ++index) {
        const qint64 child = array.at(index).toInteger(-1);
        if (child < 0 || child >= kMaxChildIndex) {
            return std::nullopt;
        }
        path.indexes.append(static_cast<int>(child));
    }
    return path;
}

/// 通道檔名裡的編號（snapshot-12.json → 12）；不符合時回傳 -1。
/// The number in a channel file name (snapshot-12.json gives 12), or -1 when the name does not match.
qint64 fileNumber(const QString& fileName, const char* prefix) {
    const QLatin1StringView head(prefix);
    const QLatin1StringView tail(kJsonSuffix);
    if (!fileName.startsWith(head) || !fileName.endsWith(tail)) {
        return -1;
    }
    const QString digits = fileName.mid(head.size(), fileName.size() - head.size() - tail.size());
    const bool allDigits = std::all_of(digits.cbegin(), digits.cend(), [](QChar c) { return c >= u'0' && c <= u'9'; });
    return !digits.isEmpty() && digits.size() <= kMaxNumberDigits && allDigits ? digits.toLongLong() : -1;
}

QByteArray readSmallFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFileBytes) {
        return {};
    }
    return file.readAll();
}

}  // namespace

std::optional<ConsoleSnapshot> parseConsoleSnapshot(const QByteArray& json) {
    const std::optional<QJsonObject> object = protocolObject(json);
    if (!object) {
        return std::nullopt;
    }
    std::optional<QList<ConsoleVariable>> variables = parseVariables(object->value(QLatin1String("variables")));
    const qint64 sequence = object->value(QLatin1String("seq")).toInteger(-1);
    if (!variables || sequence < 0) {
        return std::nullopt;
    }
    return ConsoleSnapshot{sequence, clippedText(object->value(QLatin1String("shell"))), std::move(*variables),
                           object->value(QLatin1String("truncated")).toBool()};
}

std::optional<ConsoleChildren> parseConsoleChildren(const QByteArray& json) {
    const std::optional<QJsonObject> object = protocolObject(json);
    if (!object) {
        return std::nullopt;
    }
    std::optional<QList<ConsoleVariable>> children = parseVariables(object->value(QLatin1String("children")));
    std::optional<ConsoleVariablePath> path = parsePath(object->value(QLatin1String("path")));
    const qint64 id = object->value(QLatin1String("id")).toInteger(-1);
    if (!children || !path || id < 0) {
        return std::nullopt;
    }
    return ConsoleChildren{id, std::move(*path), std::move(*children), object->value(QLatin1String("truncated")).toBool(),
                           clippedText(object->value(QLatin1String("error")))};
}

QByteArray consoleChildrenRequest(qint64 id, const ConsoleVariablePath& path) {
    QJsonArray steps;
    if (!path.name.isEmpty()) {
        steps.append(path.name);
        for (const int index : path.indexes) {
            steps.append(index);
        }
    }
    return QJsonDocument(QJsonObject{{QStringLiteral("id"), id}, {QStringLiteral("path"), steps}}).toJson(QJsonDocument::Compact);
}

QByteArray consoleSetRequest(qint64 id, const ConsoleVariablePath& path, const QString& value) {
    QJsonObject request = QJsonDocument::fromJson(consoleChildrenRequest(id, path)).object();
    request.insert(QStringLiteral("kind"), QStringLiteral("set"));
    request.insert(QStringLiteral("value"), value.left(kMaxConsoleValueChars));
    return QJsonDocument(request).toJson(QJsonDocument::Compact);
}

QString consoleRequestFileName(qint64 id) {
    return QLatin1StringView(kRequestPrefix) + QString::number(id) + QLatin1StringView(kJsonSuffix);
}

ConsoleChannelUpdate readConsoleChannel(const QString& folder, qint64 lastSequence) {
    ConsoleChannelUpdate update;
    const QDir directory(folder);
    QStringList snapshots;
    QString newest;
    qint64 newestNumber = lastSequence;
    for (const QString& name : directory.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name)) {
        if (const qint64 number = fileNumber(name, kSnapshotPrefix); number >= 0) {
            snapshots.append(name);
            if (number > newestNumber) {
                newestNumber = number;
                newest = name;
            }
        } else if (fileNumber(name, kChildrenPrefix) >= 0) {
            if (std::optional<ConsoleChildren> children = parseConsoleChildren(readSmallFile(directory.filePath(name)))) {
                update.children.append(std::move(*children));
            }
            QFile::remove(directory.filePath(name));
        }
    }
    if (!newest.isEmpty()) {
        update.snapshot = parseConsoleSnapshot(readSmallFile(directory.filePath(newest)));
        if (update.snapshot && update.snapshot->sequence <= lastSequence) {
            update.snapshot.reset();
        }
    }
    // 只刪這次列出的；之後才寫好的新摘要留給下一輪 / Only the files listed now are deleted; a snapshot written
    // after the listing is left for the next round.
    for (const QString& name : std::as_const(snapshots)) {
        QFile::remove(directory.filePath(name));
    }
    return update;
}

QByteArray consoleBridgeScript() {
    return embeddedConsoleBridge();
}

QStringList consoleCommand(const QString& interpreter, const QString& bridgePath) {
    return {interpreter, QStringLiteral("-i"), QStringLiteral("-c"), QString::fromLatin1(kBootstrap), bridgePath};
}

QProcessEnvironment consoleEnvironment(QProcessEnvironment environment, const QString& channel, bool useIPython) {
    environment.insert(QString::fromLatin1(console_channel::kChannelEnv), channel);
    environment.insert(QString::fromLatin1(console_channel::kIPythonEnv), useIPython ? QStringLiteral("1") : QStringLiteral("0"));
    return environment;
}

}  // namespace je
