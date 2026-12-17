#pragma once

#include "core/JsonPath.h"

#include <QList>
#include <QStringView>

namespace je::jsonpath {

// 前序陣列保留重複鍵與出現順序。after 可跳過整棵子樹，last 和 previous 供反向切片使用。
// Preorder preserves duplicates and source order. after skips a subtree, last and previous support reverse slices.
struct Node {
    JsonPathType type = JsonPathType::Null;
    QString key;
    int start = 0;
    int end = 0;
    int line = 1;
    int parent = -1;
    int ordinal = 0;
    int previous = -1;
    int last = -1;
    int after = -1;
};

bool readString(QStringView text, int& cursor, QString* decoded, const std::atomic_bool& cancelled, int limit = -1);
bool readNumber(QStringView text, int& cursor, const std::atomic_bool& cancelled);
bool parseDocument(QStringView text, bool comments, QList<Node>* nodes, JsonPathError& error, const std::atomic_bool& cancelled);

}  // namespace je::jsonpath
