#include "core/WorkflowLibrary.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace je {

namespace {

using Side = WorkflowChoiceSide;
using Value = QJsonValue;
using Object = QJsonObject;

QString tr(const char* source) {
    return QCoreApplication::translate("WorkflowLibrary", source);
}

QString display(const Value& value) {
    if (value.isUndefined()) return tr("(absent)");
    if (value.isString()) return value.toString();
    const auto json = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(json.mid(1, json.size() - 2));
}

Object entries(const Value& items) {
    Object result;
    for (const Value item : items.toArray()) result.insert(item["id"].toString(), item);
    return result;
}

QJsonArray ids(const Value& items) {
    QJsonArray result;
    for (const Value item : items.toArray()) result.append(item["id"]);
    return result;
}

QStringList allKeys(const Object& base, const Object& local, const Object& incoming) {
    QStringList keys = base.keys() + local.keys() + incoming.keys();
    keys.removeDuplicates();
    keys.sort();
    return keys;
}

bool changedKind(const Value& base, const Value& side) {
    return base["kind"] != side["kind"] || base["mode"] != side["mode"];
}

class Merger {
public:
    Merger(bool known, const QMap<QString, Side>& choices, WorkflowMerge& result)
        : known_(known), choices_(choices), result_(result) {}

    Object fields(const QString& prefix, const Object& base, const Object& local, const Object& incoming) {
        Object result;
        for (const auto& key : allKeys(base, local, incoming)) {
            const auto path = prefix + key;
            const auto a = base.value(key), b = local.value(key), c = incoming.value(key);
            if (key == "steps" || key == "inputs" || key == "criteria") {
                result.insert(key, collection(path, a, b, c));
            } else {
                result.insert(key, field(path, a, b, c));
            }
        }
        return result;
    }

private:
    bool known_;
    const QMap<QString, Side>& choices_;
    WorkflowMerge& result_;

    Value field(const QString& path, const Value& base, const Value& local, const Value& incoming) {
        if (local == incoming) return local;
        const bool conflict = !known_ || (local != base && incoming != base);
        if (conflict && !choices_.contains(path)) ++result_.unresolved;
        const Side side = choices_.value(path, !conflict && local == base ? Side::Incoming : Side::Local);
        result_.differences.append({path, known_ ? display(base) : tr("(unknown)"), display(local), display(incoming),
                                    conflict, side});
        return side == Side::Local ? local : incoming;
    }

    Value entry(const QString& path, const Value& base, const Value& local, const Value& incoming) {
        if (local == incoming) return local;
        if (local.isUndefined() || incoming.isUndefined() || (known_ && base.isUndefined()) ||
            (known_ && (changedKind(base, local) || changedKind(base, incoming))) ||
            changedKind(local, incoming) || local["mode"] == "ordered") {
            return field(path, base, local, incoming);
        }
        return fields(path + '/', base.toObject(), local.toObject(), incoming.toObject());
    }

    QJsonArray collection(const QString& path, const Value& base, const Value& local, const Value& incoming) {
        const auto a = entries(base), b = entries(local), c = entries(incoming);
        Object merged;
        for (const auto& id : allKeys(a, b, c)) {
            merged.insert(id, entry(path + '/' + id, a.value(id), b.value(id), c.value(id)));
        }
        const auto order = field(path + "/@order", ids(base), ids(local), ids(incoming)).toArray();
        QJsonArray result;
        for (const auto& list : {order, ids(local), ids(incoming)}) {
            for (const auto& key : list) {
                const auto item = merged.take(key.toString());
                if (!item.isUndefined()) result.append(item);
            }
        }
        return result;
    }
};

}  // namespace

WorkflowMerge mergeWorkflow(const std::optional<WorkflowDefinition>& base,
                            const WorkflowDefinition& local, const WorkflowDefinition& incoming,
                            const QMap<QString, WorkflowChoiceSide>& choices) {
    WorkflowMerge result;
    const auto a = base ? encodeWorkflow(*base) : QByteArray();
    const auto b = encodeWorkflow(local), c = encodeWorkflow(incoming);
    if ((base && (base->id != local.id || a.isEmpty())) || local.id != incoming.id || b.isEmpty() || c.isEmpty()) {
        result.error = tr("Compare valid versions of the same workflow.");
        return result;
    }
    Merger merger(base.has_value(), choices, result);
    const auto merged = merger.fields({}, QJsonDocument::fromJson(a).object(), QJsonDocument::fromJson(b).object(),
                                      QJsonDocument::fromJson(c).object());
    if (!result.unresolved) {
        auto parsed = decodeWorkflow(QJsonDocument(merged).toJson(QJsonDocument::Compact));
        result.error = parsed.error;
        result.plan = std::move(parsed.plan);
    }
    return result;
}

}  // namespace je
