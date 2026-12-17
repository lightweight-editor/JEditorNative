#pragma once

// Python 意圖動作共用的語法樹小工具（只給 syntax 內部用）。
// Small syntax-tree helpers shared by the Python intentions (internal to syntax).

#include "syntax/PythonIntentions.h"

#include <QString>
#include <QStringList>

#include <tree_sitter/api.h>

#include <cstring>
#include <initializer_list>
#include <optional>

namespace je::py {

// Tree-sitter 收到的是 UTF-16，位元組位置是字元位置的兩倍 / Tree-sitter reads UTF-16: bytes are twice the characters.
inline constexpr int kBytesPerUnit = 2;
inline constexpr int kIndentWidth = 4;

// 空節點的終點要讀子樹，會當掉：空節點一律當成位置 0
// The end of a null node reads its subtree and crashes, so a null node counts as position 0.
inline int startOf(TSNode node) {
    return ts_node_is_null(node) ? 0 : static_cast<int>(ts_node_start_byte(node)) / kBytesPerUnit;
}
inline int endOf(TSNode node) {
    return ts_node_is_null(node) ? 0 : static_cast<int>(ts_node_end_byte(node)) / kBytesPerUnit;
}
inline bool isNull(TSNode node) {
    return ts_node_is_null(node);
}
inline bool is(TSNode node, const char* type) {
    return !ts_node_is_null(node) && std::strcmp(ts_node_type(node), type) == 0;
}
inline TSNode field(TSNode node, const char* name) {
    return ts_node_child_by_field_name(node, name, static_cast<uint32_t>(std::strlen(name)));
}
inline QString textOf(const QString& text, TSNode node) {
    return text.mid(startOf(node), endOf(node) - startOf(node));
}

/// 每個意圖動作拿到的輸入 / What every intention receives.
struct Input {
    const QString& text;
    int position;
    TSNode node;
    const IntentionContext& context;
    TSNode root;
};

using Offer = std::optional<IntentionOffer>;

/// 游標處最小的具名節點 / The smallest named node at the caret.
TSNode nodeAt(const TSTree* tree, int position);
/// 自己或最近的祖先中，型別是其中之一的節點 / Self or the nearest ancestor of one of these types.
TSNode ancestor(TSNode node, std::initializer_list<const char*> types);
QList<TSNode> namedChildren(TSNode node);
/// 所有指定型別的子孫節點（深度優先、依文件順序）/ Every descendant of a type, in document order.
QList<TSNode> descendants(TSNode node, const char* type);

int lineStart(const QString& text, int position);
int lineEnd(const QString& text, int position);
QString indentAt(const QString& text, int position);
/// 一段完整的行（含第一行的縮排）/ Whole lines, including the first line's indentation.
QString linesOf(const QString& text, TSNode node);
/// 把每一行開頭的 from 縮排換成 to / Replace the leading indentation from with to on every line.
QString reindent(const QString& lines, const QString& from, const QString& to);
/// 運算式放進更大的運算式時需要的括號 / Parentheses an expression needs inside a larger one.
QString parenthesized(const QString& text, TSNode node);
/// 對一個條件取「否」，已經是 not 時直接去掉 / Negate a condition, dropping an existing not.
QString negated(const QString& text, TSNode node);

IntentionOffer offer(const char* id, const QString& title, QList<SourceEdit> edits, int caret = -1);

// 各組意圖動作 / The groups of intentions.
QList<Offer> logicIntentions(const Input& in);
QList<Offer> stringIntentions(const Input& in);
QList<Offer> codeIntentions(const Input& in);
QList<Offer> importIntentions(const Input& in);

}  // namespace je::py
