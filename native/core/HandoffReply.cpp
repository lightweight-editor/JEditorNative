#include "core/HandoffReply.h"

#include "core/PytestResults.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryFile>
#include <algorithm>

namespace je {

namespace {

using namespace handoffFormat;
const QStringList states{"", "changed", "unneeded", "clarify", "blocked"};

QString invalid(const QString& field) {
    return QCoreApplication::translate("HandoffReplies", "Invalid reply field · %1").arg(field);
}

QJsonObject itemJson(const ReplyItem& item) {
    QJsonObject obj{{"id", item.id}, {"state", states.value(static_cast<int>(item.state))}};
    if (!item.note.isEmpty()) obj.insert("note", item.note);
    if (!item.node.isEmpty()) obj.insert("node", item.node);
    if (!item.observation.isEmpty()) obj.insert("observation", item.observation);
    if (!item.path.isEmpty() || item.line || item.lines) {
        obj.insert("path", item.path);
        obj.insert("line", item.line);
        obj.insert("lines", item.lines);
    }
    return obj;
}

bool readItem(const QJsonObject& obj, ReplyItem& item) {
    constexpr int maxLine = 10000000, maxRange = 10000;
    const auto state = states.indexOf(obj.value("state").toString());
    if (state < 1) return false;
    item = {obj.value("id").toString(), static_cast<ReplyState>(state), obj.value("note").toString(),
            obj.value("path").toString(), obj.value("line").toInt(), obj.value("lines").toInt(),
            obj.value("node").toString(), obj.value("observation").toString()};
    if (!validId(item.id) || item.note.size() > ReplySheet::kText || item.observation.size() > ReplySheet::kText ||
        !safeText(item.note) || !safeText(item.observation)) return false;
    if (obj.contains("path") && (!safePath(item.path) || item.line < 1 || item.lines < 1 ||
        item.lines > maxRange || item.line > maxLine - item.lines + 1)) return false;
    return item.node.isEmpty() || (item.node.size() <= ReplySheet::kText && validTestNode(item.node) &&
                                   safePath(item.node.section("::", 0, 0)));
}

}  // namespace

SourceRef reference(const HandoffPackage& package) {
    return {package.id, fingerprint(package)};
}

SourceRef reference(const ReplySheet& reply) {
    return {reply.id, QCryptographicHash::hash(encodeReply(reply), QCryptographicHash::Sha256)};
}

QByteArray encodeReply(const ReplySheet& reply) {
    QJsonArray items;
    for (const auto& item : reply.items) {
        if (item.state != ReplyState::Unanswered) items.append(itemJson(item));
    }
    QJsonObject root{{"format", "jeditor-reply/1"}, {"id", reply.id}, {"source", reply.source.id},
                     {"digest", QString::fromLatin1(reply.source.digest.toHex())}, {"items", items}};
    if (!reply.previous.isEmpty()) root.insert("previous", reply.previous);
    if (!reply.label.isEmpty()) root.insert("label", reply.label);
    if (!reply.tree.isEmpty()) root.insert("tree", reply.tree);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

ReplyRead decodeReply(const QByteArray& bytes) {
    using namespace handoffFormat;
    if (bytes.size() > HandoffPackage::kMaxBytes) return {{}, invalid("256 KiB")};
    if (!bytes.isValidUtf8()) return {{}, invalid("UTF-8")};
    const auto obj = QJsonDocument::fromJson(bytes).object();
    ReplySheet sheet{obj.value("id").toString(),
                     {obj.value("source").toString(), QByteArray::fromHex(obj.value("digest").toString().toLatin1())},
                     obj.value("previous").toString(), obj.value("label").toString(), obj.value("tree").toString()};
    if (!validId(sheet.id) || !validId(sheet.source.id) || sheet.source.digest.size() != 32) return {{}, invalid("id/digest")};
    if (!sheet.previous.isEmpty() && (!validId(sheet.previous) || sheet.id == sheet.previous)) return {{}, invalid("previous")};
    if (sheet.label.size() > 128 || !safeText(sheet.label) || !validTree(sheet.tree)) return {{}, invalid("label/tree")};
    const auto items = obj.value("items").toArray();
    if (items.isEmpty() || items.size() > HandoffPackage::kMaxItems) return {{}, invalid("items")};
    QSet<QString> seen;
    for (const auto& value : items) {
        ReplyItem item;
        if (!readItem(value.toObject(), item) || seen.contains(item.id)) {
            return {{}, invalid(QStringLiteral("items[%1]").arg(sheet.items.size()))};
        }
        seen.insert(item.id);
        sheet.items.append(item);
    }
    const auto encoded = encodeReply(sheet);
    if (obj != QJsonDocument::fromJson(encoded).object() || fields(bytes) != fields(encoded)) return {{}, invalid("JSON")};
    return {sheet};
}

QByteArray readCopy(const QString& path) {
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) return {};
    const auto bytes = file.read(HandoffPackage::kMaxBytes + 1);
    return file.error() == QFile::NoError ? bytes : QByteArray();
}

QString saveNewCopy(const QString& path, const QByteArray& bytes) {
    return savePendingCopy(path, bytes, std::atomic_bool{false});
}

QString savePendingCopy(const QString& path, const QByteArray& bytes, const std::atomic_bool& cancelled) {
    if (cancelled.load()) return QCoreApplication::translate("HandoffReplies", "Cancelled");
    if (bytes.isEmpty() || bytes.size() > HandoffPackage::kMaxBytes) return invalid("256 KiB");
    if (QFileInfo::exists(path) || QFileInfo(path).isSymLink()) {
        return QCoreApplication::translate("HandoffReplies", "Choose a new filename.");
    }
    QTemporaryFile file(path + QStringLiteral(".XXXXXX"));
    if (!file.open() || file.write(bytes) != bytes.size() || !file.flush()) return file.errorString();
    if (cancelled.load()) return QCoreApplication::translate("HandoffReplies", "Cancelled");
    if (!file.rename(path)) return file.errorString();
    file.setAutoRemove(false);
    return {};
}

ReplyRead loadReply(const QString& path, const QString& project) {
    auto result = decodeReply(readCopy(path));
    if (!result.sheet) return result;
    const auto root = QFileInfo(project).canonicalFilePath();
    if (root.isEmpty()) return {{}, invalid("project")};
    for (const auto& item : std::as_const(result.sheet->items)) {
        bool missing = false;
        for (const auto& relative : {item.path, item.node.section("::", 0, 0)}) {
            if (!relative.isEmpty() && !handoffFormat::inside(QDir(root), relative, missing)) return {{}, invalid(item.id + ".path")};
        }
        if (missing) result.missing.insert(item.id);
    }
    return result;
}

QString replyMismatch(const HandoffPackage& source, const ReplySheet& sheet) {
    if (sheet.source.id != source.id) return invalid("source · " + sheet.source.id);
    if (sheet.source.digest != fingerprint(source)) return invalid("digest · " + sheet.source.id);
    QSet<QString> ids;
    for (const auto& item : source.items) ids.insert(item.id);
    for (const auto& item : sheet.items) {
        if (!ids.contains(item.id)) return invalid("items · " + item.id);
    }
    return {};
}

QString revisionError(const QList<ReplySheet>& replies) {
    for (const auto& sheet : replies) {
        QSet<QString> parents{sheet.previous};
        parents.remove({});
        QSet<QString> visited;
        while (!parents.isEmpty()) {
            const auto id = *parents.cbegin();
            parents.remove(id);
            if (id == sheet.id) return invalid("previous · " + id);
            visited.insert(id);
            for (const auto& other : replies) {
                if (other.id != id) continue;
                if (other.source != sheet.source) return invalid("source · " + id);
                if (!other.previous.isEmpty() && !visited.contains(other.previous)) parents.insert(other.previous);
            }
        }
    }
    return {};
}

QList<ReplyRow> compareReplies(const HandoffPackage& source, const QList<ReplySheet>& replies) {
    if (!revisionError(replies).isEmpty()) return {};
    QMap<QString, QList<Claim>> grouped;
    QMap<QString, QSet<QByteArray>> versions;
    QMap<QByteArray, ReplySheet> ordered;
    for (const auto& sheet : replies) {
        if (!replyMismatch(source, sheet).isEmpty()) continue;
        const auto ref = reference(sheet);
        ordered.insert(ref.digest, sheet);
        versions[ref.id].insert(ref.digest);
    }
    for (auto it = ordered.cbegin(); it != ordered.cend(); ++it) {
        const auto& sheet = it.value();
        const bool missing = !sheet.previous.isEmpty() && !versions.contains(sheet.previous);
        const bool collision = versions.value(sheet.id).size() > 1 || versions.value(sheet.previous).size() > 1;
        for (const auto& item : sheet.items) grouped[item.id].append({{sheet.id, it.key()}, item, missing, collision});
    }
    QList<ReplyRow> rows;
    for (const auto& item : source.items) {
        ReplyRow row{item, grouped.value(item.id)};
        QSet<QString> trees, observations, previous;
        QSet<ReplyState> statuses;
        for (const auto& claim : std::as_const(row.answers)) {
            if (!claim.collision) previous.insert(ordered.value(claim.ref.digest).previous);
        }
        for (auto& claim : row.answers) {
            claim.superseded = previous.contains(claim.ref.id);
            row.conflict |= claim.collision;
            if (claim.superseded) continue;
            statuses.insert(claim.item.state);
            const auto& tree = ordered.constFind(claim.ref.digest)->tree;
            if (!tree.isEmpty()) trees.insert(tree);
            if (!claim.item.observation.isEmpty()) observations.insert(claim.item.observation);
        }
        row.conflict |= statuses.size() > 1 || observations.size() > 1;
        row.versions = trees.size() > 1;
        std::sort(row.answers.begin(), row.answers.end(), [](const auto& a, const auto& b) { return a.ref.id < b.ref.id; });
        rows.append(row);
    }
    return rows;
}

QMap<QString, QList<VersionCandidate>> versionCandidates(const HandoffPackage& original, const HandoffPackage& next) {
    const auto linked = [](const HandoffPackage& package, const QString& id) {
        for (auto item : package.items) {
            if (item.id == id) {
                item.id.clear();
                return item;
            }
        }
        return PackageItem{};
    };
    QMap<QString, QList<VersionCandidate>> matches;
    int index = 0;
    for (auto item : original.items) {
        const auto id = item.id;
        item.id.clear();
        const auto before = linked(original, item.link);
        item.link.clear();
        int position = 0;
        for (auto candidate : next.items) {
            const bool moved = position++ != index;
            if (candidate.kind != item.kind) continue;
            const auto target = candidate.id;
            candidate.id.clear();
            const bool sameLink = before == linked(next, candidate.link);
            const bool linkedPair = !candidate.link.isEmpty() && sameLink;
            candidate.link.clear();
            matches[id].append({target, sameLink && item == candidate, moved,
                                !item.path.isEmpty() && item.path == candidate.path && item.line == candidate.line,
                                !item.node.isEmpty() && item.node == candidate.node, linkedPair});
        }
        ++index;
    }
    return matches;
}

}  // namespace je
