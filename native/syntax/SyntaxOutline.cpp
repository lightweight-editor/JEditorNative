#include "syntax/SyntaxOutline.h"

#include <QSet>

#include <tree_sitter/api.h>

#include <cstring>

namespace je {

namespace {

// LSP 的 SymbolKind / LSP SymbolKinds.
constexpr int kKindClass = 5;
constexpr int kKindMethod = 6;
constexpr int kKindFunction = 12;
// 走訪深度上限，避免病態的深層巢狀耗盡堆疊 / A depth limit so pathological nesting cannot exhaust the stack.
constexpr int kMaxDepth = 200;
constexpr int kMaxSymbols = 50000;

bool isFoldable(const char* type) {
    static const QSet<QByteArray> types = {
        "function_definition", "class_definition", "if_statement",  "elif_clause",   "else_clause",
        "for_statement",       "while_statement",  "with_statement", "try_statement", "except_clause",
        "finally_clause",      "match_statement",  "case_clause",   "string",        "argument_list",
        "parameters",          "list",             "dictionary",    "set",           "tuple",
        "parenthesized_expression", "import_from_statement", "list_comprehension", "dictionary_comprehension",
    };
    return types.contains(QByteArray::fromRawData(type, static_cast<qsizetype>(std::strlen(type))));
}

// try、if 這類敘述的本體已由子句各自摺疊；整個敘述只摺到第一個子句之前
// The clauses of try and if fold on their own; the statement as a whole folds only up to its first
// clause, so headers such as else: stay visible.
int foldEnd(TSNode node) {
    int end = static_cast<int>(ts_node_end_point(node).row);
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i) {
        const TSNode child = ts_node_named_child(node, i);
        const char* type = ts_node_type(child);
        if (std::strcmp(type, "elif_clause") == 0 || std::strcmp(type, "else_clause") == 0
            || std::strcmp(type, "except_clause") == 0 || std::strcmp(type, "finally_clause") == 0) {
            return std::min(end, static_cast<int>(ts_node_start_point(child).row) - 1);
        }
    }
    return end;
}

void collectFolds(TSNode node, int depth, QList<FoldRange>& ranges) {
    if (depth > kMaxDepth) {
        return;
    }
    const int start = static_cast<int>(ts_node_start_point(node).row);
    if (static_cast<int>(ts_node_end_point(node).row) > start && isFoldable(ts_node_type(node))) {
        ranges.append({start, foldEnd(node)});
    }
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i) {
        const TSNode child = ts_node_named_child(node, i);
        // 單行的子樹不可能有可摺疊的東西 / A single-line subtree cannot hold anything foldable.
        if (ts_node_end_point(child).row > ts_node_start_point(child).row) {
            collectFolds(child, depth + 1, ranges);
        }
    }
}

void collectSymbols(TSNode node, const QString& text, int depth, bool inClass, QList<SymbolEntry>& symbols,
                    const std::atomic_bool* cancel) {
    if (depth > kMaxDepth) {
        return;
    }
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i) {
        if (symbols.size() >= kMaxSymbols || (cancel && cancel->load(std::memory_order_relaxed))) {
            return;
        }
        TSNode child = ts_node_named_child(node, i);
        if (std::strcmp(ts_node_type(child), "decorated_definition") == 0) {
            child = ts_node_child_by_field_name(child, "definition", static_cast<uint32_t>(std::strlen("definition")));
        }
        if (ts_node_is_null(child)) {
            continue;
        }
        const char* type = ts_node_type(child);
        const bool isClass = std::strcmp(type, "class_definition") == 0;
        const bool isFunction = std::strcmp(type, "function_definition") == 0;
        if (!isClass && !isFunction) {
            continue;
        }
        const TSNode name = ts_node_child_by_field_name(child, "name", static_cast<uint32_t>(std::strlen("name")));
        if (ts_node_is_null(name) || ts_node_is_missing(name)) {
            continue;
        }
        SymbolEntry entry;
        // 文字以 UTF-16 交給 Tree-sitter，位元組位移是字元位置的兩倍
        // Text goes to Tree-sitter as UTF-16, so byte offsets are twice the character positions.
        const uint32_t from = ts_node_start_byte(name) / 2;
        entry.name = text.mid(from, ts_node_end_byte(name) / 2 - from);
        entry.kind = isClass ? kKindClass : (inClass ? kKindMethod : kKindFunction);
        entry.depth = depth;
        const TSPoint point = ts_node_start_point(name);
        entry.position = {static_cast<int>(point.row), static_cast<int>(point.column / 2)};
        symbols.append(entry);
        const TSNode body = ts_node_child_by_field_name(child, "body", static_cast<uint32_t>(std::strlen("body")));
        if (!ts_node_is_null(body)) {
            collectSymbols(body, text, depth + 1, isClass, symbols, cancel);
        }
    }
}

}  // namespace

QList<FoldRange> syntaxFoldRanges(const TSTree* tree) {
    QList<FoldRange> ranges;
    if (tree != nullptr) {
        collectFolds(ts_tree_root_node(tree), 0, ranges);
    }
    return normalizeFoldRanges(ranges);
}

QList<SymbolEntry> syntaxSymbols(const TSTree* tree, const QString& text, const std::atomic_bool* cancel) {
    QList<SymbolEntry> symbols;
    if (tree != nullptr) {
        collectSymbols(ts_tree_root_node(tree), text, 0, false, symbols, cancel);
    }
    return cancel && cancel->load() ? QList<SymbolEntry>{} : symbols;
}

}  // namespace je
