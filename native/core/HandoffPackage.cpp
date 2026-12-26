#include "core/HandoffPackage.h"

#include "core/AgentHandoff.h"
#include "core/PytestResults.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>
#include <utility>

namespace je {

namespace handoffFormat {

using Kind = PackageItem::Kind;
const QStringList kinds{"scope", "comment", "test", "criterion"};
constexpr int kMaxPath = 4096;
constexpr int kMaxLine = 10000000;
constexpr int kMaxRange = 10000;

bool safeText(const QString& text) {
    static const QRegularExpression forbidden(QStringLiteral(R"([\p{Cc}\p{Cf}\p{Zl}\p{Zp}])"));
    return text.isValidUtf16() && !text.contains(forbidden);
}

bool validId(const QString& text) {
    static const QRegularExpression id(QStringLiteral(R"(\A[A-Za-z0-9_-]{1,64}\z)"));
    return id.match(text).hasMatch();
}

bool validTree(const QString& text) {
    static const QRegularExpression tree(QStringLiteral(R"(\A[0-9a-f]{40}([0-9a-f]{24})?\z)"));
    return text.isEmpty() || tree.match(text).hasMatch();
}

QString itemPath(const PackageItem& item) {
    if (item.kind == Kind::Test) {
        return item.node.section(QStringLiteral("::"), 0, 0);
    }
    QString path = item.path;
    if (item.kind == Kind::Scope) {
        if (path.startsWith(u'!')) {
            path.remove(0, 1);
        }
        if (path.endsWith(u'/')) {
            path.chop(1);
        }
    }
    return path;
}

bool safePath(const QString& path) {
    static const QRegularExpression reserved(QStringLiteral(R"(\A(?:\.git\z|(?:aux|con|nul|prn|com[0-9¹²³]|lpt[0-9¹²³])(?:\.|\z))|[<>:"\\|?*])"),
                                             QRegularExpression::CaseInsensitiveOption);
    if (path.size() > kMaxPath || !safeText(path)) {
        return false;
    }
    for (const auto& part : path.split(u'/')) {
        if (part.isEmpty() || part.trimmed() != part || part.endsWith(u'.') || part.contains(reserved)) {
            return false;
        }
    }
    return true;
}

QJsonObject observationJson(const PackageObservation& value) {
    QJsonObject object{{"outcome", value.outcome}, {"sampled", value.sampled.toUTC().toString(Qt::ISODateWithMs)}};
    if (!value.tree.isEmpty()) object.insert("tree", value.tree);
    if (!value.testDigest.isEmpty()) object.insert("testDigest", value.testDigest);
    if (!value.configDigest.isEmpty()) object.insert("configDigest", value.configDigest);
    if (!value.failurePath.isEmpty()) {
        object.insert("failurePath", value.failurePath);
        object.insert("failureLine", value.failureLine);
    }
    return object;
}

QJsonObject itemJson(const PackageItem& item, int version) {
    QJsonObject object{{"id", item.id}, {"kind", kinds.at(item.kind)}};
    if (item.kind == Kind::Scope || item.kind == Kind::Comment) {
        object.insert("path", item.path);
    }
    if (item.kind == Kind::Comment) {
        object.insert("line", item.line);
        object.insert("lines", item.lines);
        if (item.deleted) object.insert("deleted", true);
        if (!item.tree.isEmpty()) object.insert("tree", item.tree);
        if (!item.text.isEmpty()) object.insert("text", item.text);
    } else if (item.kind == Kind::Criterion) {
        object.insert("text", item.text);
        if (!item.link.isEmpty()) object.insert("link", item.link);
    } else if (item.kind == Kind::Test) {
        object.insert("node", item.node);
        if (version == 2 && item.observation) {
            object.insert("observation", observationJson(*item.observation));
        }
    }
    return object;
}

QString readObservation(const QJsonObject& object, PackageObservation& value) {
    static const QStringList outcomes{"passed", "failed", "error", "skipped"};
    static const QRegularExpression digest(QStringLiteral(R"(\A[0-9a-f]{64}\z)"));
    value = {object.value("outcome").toString(), QDateTime::fromString(object.value("sampled").toString(), Qt::ISODateWithMs),
             object.value("tree").toString(), object.value("testDigest").toString(), object.value("configDigest").toString(),
             object.value("failurePath").toString(), object.value("failureLine").toInt()};
    if (!outcomes.contains(value.outcome)) return "outcome";
    if (!value.sampled.isValid()) return "sampled";
    if (!validTree(value.tree)) return "tree";
    if (!value.testDigest.isEmpty() && !digest.match(value.testDigest).hasMatch()) return "testDigest";
    if (!value.configDigest.isEmpty() && !digest.match(value.configDigest).hasMatch()) return "configDigest";
    if (!value.failurePath.isEmpty() && (!safePath(value.failurePath) || value.failureLine <= 0 || value.failureLine > kMaxLine)) {
        return "failurePath/failureLine";
    }
    return object == observationJson(value) ? QString() : QStringLiteral("observation");
}

QString readItem(const QJsonObject& object, int version, PackageItem& item) {
    item.id = object.value("id").toString();
    const auto kind = kinds.indexOf(object.value("kind").toString());
    if (!validId(item.id)) return "id";
    if (kind < 0) return "kind";
    item.kind = static_cast<Kind>(kind);
    item.path = object.value("path").toString();
    item.line = object.value("line").toInt();
    item.lines = object.value("lines").toInt();
    item.deleted = object.value("deleted").toBool();
    item.tree = object.value("tree").toString();
    item.node = object.value("node").toString();
    item.text = object.value("text").toString();
    item.link = object.value("link").toString();
    if (item.kind == Kind::Scope && !validScopePath(item.path)) return "path";
    if (item.kind == Kind::Test && (!safeText(item.node) || !validTestNode(item.node))) return "node";
    if (item.kind != Kind::Criterion && !safePath(itemPath(item))) return "path";
    if (item.kind == Kind::Comment && (item.line <= 0 || item.line > kMaxLine || item.lines <= 0 || item.lines > kMaxRange)) {
        return "line/lines";
    }
    if (!safeText(item.text) || (item.kind == Kind::Criterion && item.text.trimmed().isEmpty())) return "text";
    if (!validTree(item.tree)) return "tree";
    if (object.contains("observation")) {
        if (item.kind != Kind::Test || version != 2) return "observation";
        const auto error = readObservation(object.value("observation").toObject(), item.observation.emplace());
        if (!error.isEmpty()) return error;
    }
    const auto allowed = itemJson(item, version);
    for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
        if (allowed.value(it.key()) != it.value()) {
            return validId(it.key()) ? QStringLiteral("field [%1]").arg(it.key()) : QStringLiteral("unknown key");
        }
    }
    return object == allowed ? QString() : QStringLiteral("kind");
}

// QJsonObject 會合併同名欄位，解析前後的欄位數必須一致。
// QJsonObject merges duplicate keys. Count fields outside strings before and after parsing.
int fields(const QByteArray& data) {
    bool quoted = false;
    int count = 0;
    for (qsizetype i = 0; i < data.size(); ++i) {
        const char ch = data.at(i);
        if (quoted && ch == '\\') {
            ++i;
        } else if (ch == '"') {
            quoted = !quoted;
        } else if (!quoted && ch == ':') {
            ++count;
        }
    }
    return count;
}

PackageRead invalid(const QString& field) {
    return {{}, QCoreApplication::translate("HandoffPackage", "Invalid handoff field · %1").arg(field)};
}

bool inside(const QDir& root, const QString& relative, bool& missing) {
    QString path = root.path();
    for (const auto& part : relative.split(u'/')) {
        path += u'/' + part;
        const QFileInfo info(path);
        if (info.isSymLink() || info.isJunction()) return false;
        if (!info.exists()) {
            missing = true;
            return true;
        }
        const auto canonical = info.canonicalFilePath();
        const auto local = root.relativeFilePath(canonical);
        if (canonical.isEmpty() || !safePath(local)) return false;
    }
    return true;
}

}  // namespace handoffFormat

using namespace handoffFormat;

QByteArray fingerprint(const HandoffPackage& package) {
    return QCryptographicHash::hash(encodePackage(package), QCryptographicHash::Sha256);
}

QByteArray encodePackage(const HandoffPackage& package) {
    QJsonArray items;
    for (const auto& item : package.items) {
        items.append(itemJson(item, package.version));
    }
    QJsonObject object{{"format", QStringLiteral("jeditor-handoff/%1").arg(package.version)}, {"id", package.id}, {"items", items}};
    if (!package.previous.isEmpty()) object.insert("previous", package.previous);
    if (!package.tree.isEmpty()) object.insert("tree", package.tree);
    return QJsonDocument(object).toJson(QJsonDocument::Indented);
}

PackageRead decodePackage(const QByteArray& bytes) {
    if (bytes.size() > HandoffPackage::kMaxBytes) return invalid("256 KiB");
    if (!bytes.isValidUtf8()) return invalid("UTF-8");
    const auto doc = QJsonDocument::fromJson(bytes);
    if (!doc.isObject()) return invalid("JSON");
    const auto object = doc.object();
    const auto format = object.value("format").toString();
    if (format != "jeditor-handoff/1" && format != "jeditor-handoff/2") {
        return {{}, QCoreApplication::translate("HandoffPackage", "Unsupported format. Export version 1 or 2.")};
    }
    HandoffPackage package;
    package.version = format.endsWith(u'1') ? 1 : 2;
    package.id = object.value("id").toString();
    package.previous = object.value("previous").toString();
    package.tree = object.value("tree").toString();
    if (!validId(package.id)) return invalid("id");
    if (!package.previous.isEmpty() && (!validId(package.previous) || package.previous == package.id)) return invalid("previous");
    if (!validTree(package.tree)) return invalid("tree");
    const auto items = object.value("items").toArray();
    if (items.isEmpty() || items.size() > HandoffPackage::kMaxItems) return invalid("items [1…100]");
    QSet<QString> ids, targets;
    for (const auto& entry : items) {
        auto& item = package.items.emplaceBack();
        QString error = readItem(entry.toObject(), package.version, item);
        if (error.isEmpty() && ids.contains(item.id)) error = "id";
        if (!error.isEmpty()) return invalid(QStringLiteral("items[%1].%2").arg(package.items.size() - 1).arg(error));
        ids.insert(item.id);
        if (item.kind == Kind::Test || item.kind == Kind::Comment) targets.insert(item.id);
    }
    for (const auto& item : std::as_const(package.items)) {
        if (!item.link.isEmpty() && !targets.contains(item.link)) return invalid(item.id + ".link");
    }
    const auto encoded = encodePackage(package);
    const auto canonical = QJsonDocument::fromJson(encoded).object();
    if (object != canonical) {
        for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
            if (canonical.value(it.key()) != it.value()) return invalid(validId(it.key()) ? it.key() : QStringLiteral("unknown key"));
        }
        return invalid("JSON");
    }
    if (fields(encoded) != fields(bytes)) return invalid("duplicate key");
    return {package};
}

PackageRead loadPackage(const QString& path, const QString& project) {
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) return invalid("file");
    if (file.size() > HandoffPackage::kMaxBytes) return invalid("256 KiB");
    auto read = decodePackage(file.read(HandoffPackage::kMaxBytes + 1));
    if (file.error() != QFile::NoError) return {{}, file.errorString()};
    if (!read.package) return read;
    const auto root = QFileInfo(project).canonicalFilePath();
    if (root.isEmpty()) return invalid("project");
    for (const auto& item : std::as_const(read.package->items)) {
        bool missing = false;
        if (item.kind != Kind::Criterion && !inside(QDir(root), itemPath(item), missing)) return invalid(item.id + ".path");
        if (item.observation && !item.observation->failurePath.isEmpty() &&
            !inside(QDir(root), item.observation->failurePath, missing)) return invalid(item.id + ".failurePath");
        if (missing) read.missing.insert(item.id);
    }
    return read;
}

QString savePackage(const QString& path, const QByteArray& bytes) {
    if (const auto read = decodePackage(bytes); !read.package) return read.error;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        return file.errorString();
    }
    return {};
}

bool PackageInbox::conflicts(const HandoffPackage& package) const {
    const auto hash = fingerprint(package);
    return std::any_of(items.cbegin(), items.cend(), [&](const auto& entry) {
        return entry.packageId == package.id && entry.fingerprint != hash;
    });
}

bool PackageInbox::contains(const QString& packageId, const QString& itemId) const {
    return std::any_of(items.cbegin(), items.cend(), [&](const auto& entry) {
        return entry.packageId == packageId && entry.item.id == itemId;
    });
}

bool PackageInbox::include(const HandoffPackage& package, const QSet<QString>& ids) {
    if (conflicts(package)) return false;
    auto selected = items;
    const auto hash = fingerprint(package);
    for (const auto& item : package.items) {
        if (ids.contains(item.id) && !contains(package.id, item.id)) selected.append({package.id, hash, item});
    }
    if (selected.size() > HandoffPackage::kMaxItems) return false;
    items = selected;
    return true;
}

}  // namespace je
