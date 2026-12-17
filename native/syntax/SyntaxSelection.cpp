#include "syntax/SyntaxSelection.h"

#include <tree_sitter/api.h>

namespace je {

namespace {

// Tree-sitter 收到的是 UTF-16，位元組位置是字元位置的兩倍 / Tree-sitter reads UTF-16, so bytes are twice the characters.
constexpr int kBytesPerUnit = 2;

}  // namespace

QList<TextRange> syntaxRanges(const TSTree* tree, int start, int end) {
    QList<TextRange> ranges;
    if (tree == nullptr) {
        return ranges;
    }
    const TSNode root = ts_tree_root_node(tree);
    TSNode node = ts_node_descendant_for_byte_range(root, static_cast<uint32_t>(start * kBytesPerUnit),
                                                    static_cast<uint32_t>(end * kBytesPerUnit));
    while (!ts_node_is_null(node)) {
        const TextRange range{static_cast<int>(ts_node_start_byte(node)) / kBytesPerUnit,
                              static_cast<int>(ts_node_end_byte(node)) / kBytesPerUnit};
        if (range.start <= start && range.end >= end && (ranges.isEmpty() || !(ranges.last() == range))) {
            ranges.append(range);
        }
        node = ts_node_parent(node);
    }
    return ranges;
}

}  // namespace je
