#pragma once

#include "core/LspFeatures.h"
#include "core/LspTypes.h"

#include <QList>
#include <QString>

#include <atomic>

struct TSTree;

namespace je {

/// 從 Tree-sitter 語法樹找出可摺疊的區段：函式、類別、複合敘述、多行字串與括號。
/// Foldable regions from a Tree-sitter tree: functions, classes, compound statements, multi-line
/// strings and brackets.
QList<FoldRange> syntaxFoldRanges(const TSTree* tree);

/// 語法樹裡的類別與函式定義，供沒有語言伺服器時的結構面板使用。
/// The class and function definitions in a tree, for the Structure panel when no server is running.
QList<SymbolEntry> syntaxSymbols(const TSTree* tree, const QString& text, const std::atomic_bool* cancel = nullptr);

}  // namespace je
