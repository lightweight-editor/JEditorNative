#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>

namespace je {

/// 模糊比對分數：pattern 的每個字元依序出現在 candidate 中時回傳 >= 0，否則 -1。
/// Fuzzy score: >= 0 when every character of pattern appears in order in candidate, -1 otherwise.
/// Matches at word starts and consecutive matches score higher; case is ignored.
int fuzzyScore(QStringView pattern, QStringView candidate);

/// 依分數排序候選項（路徑的檔名部分優先），回傳索引，最多 limit 個。
/// Rank candidates by score, preferring matches inside a path's file name; returns indices, at most limit.
/// An empty pattern keeps the original order.
QList<int> fuzzyRank(const QString& pattern, const QStringList& candidates, int limit);

}  // namespace je
