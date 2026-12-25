#pragma once

#include "core/LspTypes.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>

namespace je {

/// workspace/symbol 的一筆結果 / One result of workspace/symbol.
struct WorkspaceSymbolEntry {
    QString name;
    QString container;
    int kind = 0;
    QString path;
    LspPosition position;
};

/// 解析 workspace/symbol（SymbolInformation[] 或 WorkspaceSymbol[]）/ Parse workspace/symbol results.
QList<WorkspaceSymbolEntry> parseWorkspaceSymbols(const QJsonValue& result);

/// 類別一類的符號（class、interface、struct、enum）/ Whether a symbol kind is class-like.
bool isClassLikeKind(int kind);

/// 呼叫或型別階層的一個項目，raw 是伺服器原本的物件（之後的請求要原樣送回）。
/// One call- or type-hierarchy item; raw is the server's own object, sent back verbatim later.
struct HierarchyItem {
    QString name;
    QString detail;
    QString path;
    LspPosition position;
    QJsonObject raw;
};

HierarchyItem parseHierarchyItem(const QJsonObject& object);

/// 解析 prepareCallHierarchy／prepareTypeHierarchy／supertypes／subtypes 的項目陣列。
/// Parse the item arrays of prepareCallHierarchy, prepareTypeHierarchy, supertypes and subtypes.
QList<HierarchyItem> parseHierarchyItems(const QJsonValue& result);

/// 解析 incomingCalls（取 from）或 outgoingCalls（取 to）/ Parse incomingCalls (from) or outgoingCalls (to).
QList<HierarchyItem> parseHierarchyCalls(const QJsonValue& result, bool incoming);

/// 名稱在這一行的第幾欄；`a.b` 指的是 b。整個字相符才算，找不到就是 -1。
/// The column of a name on this line; `a.b` means b. Only whole words count, and -1 means not found.
int symbolColumn(QStringView line, QStringView symbol);

}  // namespace je
