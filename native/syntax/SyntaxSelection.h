#pragma once

#include "core/SelectionRanges.h"

#include <QList>

struct TSTree;

namespace je {

/// 語法樹裡包住 [start, end) 的節點範圍，由小到大（QString 位置）/ The syntax nodes enclosing [start, end), smallest first.
QList<TextRange> syntaxRanges(const TSTree* tree, int start, int end);

}  // namespace je
