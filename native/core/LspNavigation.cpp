#include "core/LspNavigation.h"

#include <QJsonArray>

namespace je {

namespace {

// LSP 的 SymbolKind / LSP SymbolKinds.
constexpr int kKindClass = 5;
constexpr int kKindEnum = 10;
constexpr int kKindInterface = 11;
constexpr int kKindStruct = 23;

}  // namespace

QList<WorkspaceSymbolEntry> parseWorkspaceSymbols(const QJsonValue& result) {
    QList<WorkspaceSymbolEntry> symbols;
    for (const QJsonValue& value : result.toArray()) {
        const QJsonObject object = value.toObject();
        const QJsonObject location = object.value("location").toObject();
        WorkspaceSymbolEntry entry;
        entry.name = object.value("name").toString();
        entry.container = object.value("containerName").toString();
        entry.kind = object.value("kind").toInt();
        entry.path = uriToPath(location.value("uri").toString());
        // WorkspaceSymbol 的位置可以只有 uri / A WorkspaceSymbol location may carry only a uri.
        if (location.contains("range")) {
            entry.position = parseRange(location.value("range")).start;
        }
        if (!entry.name.isEmpty() && !entry.path.isEmpty()) {
            symbols.append(entry);
        }
    }
    return symbols;
}

bool isClassLikeKind(int kind) {
    return kind == kKindClass || kind == kKindEnum || kind == kKindInterface || kind == kKindStruct;
}

HierarchyItem parseHierarchyItem(const QJsonObject& object) {
    HierarchyItem item;
    item.name = object.value("name").toString();
    item.detail = object.value("detail").toString();
    item.path = uriToPath(object.value("uri").toString());
    const QJsonValue range = object.contains("selectionRange") ? object.value("selectionRange") : object.value("range");
    item.position = parseRange(range).start;
    item.raw = object;
    return item;
}

QList<HierarchyItem> parseHierarchyItems(const QJsonValue& result) {
    QList<HierarchyItem> items;
    for (const QJsonValue& value : result.toArray()) {
        items.append(parseHierarchyItem(value.toObject()));
    }
    return items;
}

QList<HierarchyItem> parseHierarchyCalls(const QJsonValue& result, bool incoming) {
    QList<HierarchyItem> items;
    for (const QJsonValue& value : result.toArray()) {
        items.append(parseHierarchyItem(value.toObject().value(incoming ? "from" : "to").toObject()));
    }
    return items;
}

}  // namespace je
