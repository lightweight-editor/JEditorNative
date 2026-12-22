#pragma once

#include "core/LspTypes.h"

#include <atomic>
#include <functional>
#include <optional>
#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>

namespace je {

struct FileQuery {
    QString pattern;
    std::optional<LspPosition> position;
};

/// 路徑後的行與欄從 1 起算，轉換成編輯器的座標 / Convert one-based path:line[:column] to editor coordinates.
FileQuery parseFileQuery(const QString& text);

/// 模糊比對分數：pattern 的每個字元依序出現在 candidate 中時回傳 >= 0，否則 -1。
/// Fuzzy score: >= 0 when every character of pattern appears in order in candidate, -1 otherwise.
/// Matches at word starts and consecutive matches score higher; case is ignored.
int fuzzyScore(QStringView pattern, QStringView candidate);

/// 符合的字元在 candidate 裡的位置，由小到大，給介面標出來；連續出現的優先，不符合時是空的。
/// Where the matched characters sit in candidate, ascending, for the interface to mark. A run of consecutive
/// characters is preferred; empty when the pattern does not match.
QList<int> fuzzyPositions(QStringView pattern, QStringView candidate);

/// 依分數排序候選項（路徑的檔名部分優先），回傳索引，最多 limit 個。
/// Rank candidates by score, preferring matches inside a path's file name; returns indices, at most limit.
/// An empty pattern keeps the original order.
QList<int> fuzzyRank(const QString& pattern, const QStringList& candidates, int limit);

/// 從不可變的快照按需讀取比對字串，nullopt 表示這一列不參與本次搜尋。
/// Read keys from an immutable snapshot on demand. A nullopt skips the row.
using FuzzyKey = std::function<std::optional<QString>(int)>;
QList<int> fuzzyRank(const QString& pattern, int size, const FuzzyKey& key, int limit, const std::atomic_bool* cancel);

}  // namespace je
