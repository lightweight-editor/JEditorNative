#include "core/ReplyChecklist.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace je {

namespace {

QJsonObject refJson(const SourceRef& ref) {
    return {{"id", ref.id}, {"digest", QString::fromLatin1(ref.digest.toHex())}};
}

bool readRef(const QJsonObject& obj, SourceRef& ref) {
    ref = {obj.value("id").toString(), QByteArray::fromHex(obj.value("digest").toString().toLatin1())};
    return handoffFormat::validId(ref.id) && ref.digest.size() == 32;
}

}  // namespace

QByteArray encodeChecklist(const ReplyChecklist& list, bool includeText) {
    QJsonArray replies;
    for (const auto& ref : list.replies) replies.append(refJson(ref));
    QJsonObject pairs, pending;
    for (auto it = list.pairs.cbegin(); it != list.pairs.cend(); ++it) pairs.insert(it.key(), it.value());
    for (auto it = list.pending.cbegin(); it != list.pending.cend(); ++it) {
        pending.insert(it.key(), includeText ? it.value() : QString());
    }
    QJsonObject obj{{"format", "jeditor-checklist/1"}, {"source", refJson(list.source)}, {"replies", replies},
                    {"pairs", pairs}, {"pending", pending}, {"selected", list.selected}, {"filter", list.filter}};
    if (!list.next.id.isEmpty()) obj.insert("next", refJson(list.next));
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

std::optional<ReplyChecklist> decodeChecklist(const QByteArray& bytes) {
    using namespace handoffFormat;
    if (bytes.size() > HandoffPackage::kMaxBytes || !bytes.isValidUtf8()) return {};
    const auto obj = QJsonDocument::fromJson(bytes).object();
    ReplyChecklist list;
    if (!readRef(obj.value("source").toObject(), list.source)) return {};
    if (obj.contains("next") && !readRef(obj.value("next").toObject(), list.next)) return {};
    const auto replies = obj.value("replies").toArray();
    if (replies.size() > ReplySheet::kLimit) return {};
    for (const auto& value : replies) {
        SourceRef ref;
        if (!readRef(value.toObject(), ref) || list.replies.contains(ref)) return {};
        list.replies.append(ref);
    }
    const auto pairs = obj.value("pairs").toObject();
    if (pairs.size() > HandoffPackage::kMaxItems || (!pairs.isEmpty() && list.next.id.isEmpty())) return {};
    for (auto it = pairs.constBegin(); it != pairs.constEnd(); ++it) {
        const auto id = it.value().toString();
        if (!validId(it.key()) || !validId(id)) return {};
        list.pairs.insert(it.key(), id);
    }
    const auto pending = obj.value("pending").toObject();
    if (pending.size() > HandoffPackage::kMaxItems) return {};
    for (auto it = pending.constBegin(); it != pending.constEnd(); ++it) {
        const auto question = it.value().toString();
        if (!validId(it.key()) || !safeText(question) || question.size() > ReplySheet::kText) return {};
        list.pending.insert(it.key(), question);
    }
    list.selected = obj.value("selected").toString();
    list.filter = obj.value("filter").toInt();
    if ((!list.selected.isEmpty() && !validId(list.selected)) || list.filter < 0 || list.filter > 5) return {};
    const auto encoded = encodeChecklist(list, true);
    if (QJsonDocument::fromJson(encoded).object() != obj || fields(encoded) != fields(bytes)) return {};
    return list;
}

bool checklistMatches(const ReplyChecklist& list, const HandoffPackage& source, const HandoffPackage* next) {
    if (reference(source) != list.source || (next && reference(*next) != list.next)) return false;
    QMap<QString, PackageItem::Kind> originals, revised;
    for (const auto& item : source.items) originals.insert(item.id, item.kind);
    if (!list.selected.isEmpty() && !originals.contains(list.selected)) return false;
    if (next) {
        for (const auto& item : next->items) revised.insert(item.id, item.kind);
    }
    for (auto it = list.pairs.cbegin(); it != list.pairs.cend(); ++it) {
        if (!originals.contains(it.value())) return false;
        if (next && (!revised.contains(it.key()) || revised.value(it.key()) != originals.value(it.value()))) return false;
    }
    if (!next && !list.next.id.isEmpty()) return true;
    for (auto it = list.pending.cbegin(); it != list.pending.cend(); ++it) {
        if (!(next ? revised : originals).contains(it.key())) return false;
    }
    return true;
}

}  // namespace je
