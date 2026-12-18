#include "core/WorkContexts.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <optional>

namespace je {

namespace {

std::optional<WorkContext> readContext(const QJsonObject& object) {
    WorkContext context;
    context.name = object.value("name").toString().trimmed();
    context.current = object.value("current").toString();
    context.states = object.value("states").toObject();
    context.saved = QDateTime::fromString(object.value("saved").toString(), Qt::ISODateWithMs);
    context.seconds = std::max<qint64>(0, object.value("seconds").toInteger());
    const QJsonArray files = object.value("files").toArray();
    if (context.name.isEmpty() || context.name.size() > kMaxContextName || files.size() > kMaxContextFiles) {
        return {};
    }
    for (const auto& file : files) {
        if (!file.isString() || file.toString().isEmpty()) {
            return {};
        }
        context.files.append(file.toString());
    }
    return context;
}

QJsonObject contextObject(const WorkContext& context) {
    return {{"name", context.name},
            {"files", QJsonArray::fromStringList(context.files)},
            {"current", context.current},
            {"states", context.states},
            {"saved", context.saved.toString(Qt::ISODateWithMs)},
            {"seconds", context.seconds}};
}

}  // namespace

QList<WorkContext> readWorkContexts(const QByteArray& json) {
    QList<WorkContext> contexts;
    for (const auto& value : QJsonDocument::fromJson(json).array()) {
        const auto context = readContext(value.toObject());
        const bool duplicate = context && std::any_of(contexts.cbegin(), contexts.cend(), [&context](const WorkContext& existing) {
            return existing.name == context->name;
        });
        if (context && !duplicate && contexts.size() < kMaxWorkContexts) {
            contexts.append(*context);
        }
    }
    std::stable_sort(contexts.begin(), contexts.end(),
                     [](const WorkContext& left, const WorkContext& right) { return left.saved > right.saved; });
    return contexts;
}

QByteArray writeWorkContexts(const QList<WorkContext>& contexts) {
    QJsonArray array;
    for (const auto& context : contexts) {
        array.append(contextObject(context));
    }
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

QList<WorkContext> withContext(QList<WorkContext> contexts, WorkContext context) {
    context.name = context.name.trimmed();
    if (context.name.isEmpty() || context.name.size() > kMaxContextName) {
        return contexts;
    }
    context.files = context.files.mid(0, kMaxContextFiles);
    // 重新儲存同名情境時保留已累計的時間 / Saving a context again keeps its accumulated time.
    for (const auto& existing : std::as_const(contexts)) {
        if (existing.name == context.name) {
            context.seconds = std::max(context.seconds, existing.seconds);
        }
    }
    contexts = withoutContext(std::move(contexts), context.name);
    contexts.prepend(std::move(context));
    return contexts.mid(0, kMaxWorkContexts);
}

QList<WorkContext> withoutContext(QList<WorkContext> contexts, const QString& name) {
    contexts.removeIf([&name](const WorkContext& context) { return context.name == name.trimmed(); });
    return contexts;
}

QList<WorkContext> withTimeSpent(QList<WorkContext> contexts, const QString& name, qint64 seconds) {
    const qint64 added = std::clamp<qint64>(seconds, 0, kMaxContextSecondsPerUpdate);
    for (auto& context : contexts) {
        if (context.name == name.trimmed()) {
            context.seconds += added;
        }
    }
    return contexts;
}

}  // namespace je
