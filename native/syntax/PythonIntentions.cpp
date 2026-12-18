#include "syntax/PythonIntentions.h"

#include "syntax/PythonNodes.h"

#include <QSet>

#include <algorithm>

extern "C" const TSLanguage* tree_sitter_python(void);

namespace je {

void TreeDeleter::operator()(TSTree* tree) const {
    ts_tree_delete(tree);
}

PythonTree parsePython(const QString& text) {
    TSParser* parser = ts_parser_new();
    ts_parser_set_language(parser, tree_sitter_python());
    TSTree* tree = ts_parser_parse_string_encoding(parser, nullptr, reinterpret_cast<const char*>(text.utf16()),
                                                   static_cast<uint32_t>(text.size() * py::kBytesPerUnit),
                                                   TSInputEncodingUTF16LE);
    ts_parser_delete(parser);
    return PythonTree(tree);
}

QString applySourceEdits(QString text, QList<SourceEdit> edits) {
    // 從後往前套用，前面的位置才不會被推移 / Apply from the end so earlier positions stay valid.
    std::stable_sort(edits.begin(), edits.end(), [](const SourceEdit& left, const SourceEdit& right) {
        return left.start > right.start;
    });
    for (const SourceEdit& edit : edits) {
        text.replace(edit.start, edit.end - edit.start, edit.text);
    }
    return text;
}

QList<IntentionOffer> pythonIntentions(const TSTree* tree, const QString& text, int position,
                                       const IntentionContext& context) {
    QList<IntentionOffer> result;
    if (tree == nullptr) {
        return result;
    }
    const TSNode node = py::nodeAt(tree, position);
    if (py::isNull(node)) {
        return result;
    }
    const py::Input input{text, position, node, context, ts_tree_root_node(tree)};
    QSet<QString> seen;
    for (const auto& group : {py::logicIntentions, py::stringIntentions, py::codeIntentions, py::importIntentions}) {
        for (const py::Offer& offer : group(input)) {
            if (offer && !seen.contains(offer->id)) {
                seen.insert(offer->id);
                result.append(*offer);
            }
        }
    }
    return result;
}

namespace py {

TSNode nodeAt(const TSTree* tree, int position) {
    const TSNode root = ts_tree_root_node(tree);
    const auto at = [&root](int offset) {
        const auto byte = static_cast<uint32_t>(std::max(0, offset) * kBytesPerUnit);
        return ts_node_named_descendant_for_byte_range(root, byte, byte);
    };
    const TSNode node = at(position);
    if (position == 0) {
        return node;
    }
    // 游標緊貼在一個字的右邊（例如剛打完）時，取左邊那個較窄的節點
    // With the caret right after a word (just typed, say), take the narrower node on its left.
    const TSNode left = at(position - 1);
    const bool leftEndsHere = !isNull(left) && endOf(left) == position && !is(left, "module");
    const bool narrower = isNull(node) || startOf(node) == position
                          || (startOf(left) >= startOf(node) && endOf(left) <= endOf(node) && !ts_node_eq(left, node));
    return leftEndsHere && narrower ? left : node;
}

TSNode ancestor(TSNode node, std::initializer_list<const char*> types) {
    for (; !isNull(node); node = ts_node_parent(node)) {
        for (const char* type : types) {
            if (is(node, type)) {
                return node;
            }
        }
    }
    return node;
}

QList<TSNode> namedChildren(TSNode node) {
    QList<TSNode> children;
    // 空節點（例如沒有基底類別時的 superclasses）讀子節點數會當掉
    // A null node, such as missing superclasses, would crash when asked for its children.
    if (ts_node_is_null(node)) {
        return children;
    }
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i) {
        children.append(ts_node_named_child(node, i));
    }
    return children;
}

QList<TSNode> descendants(TSNode node, const char* type) {
    QList<TSNode> found;
    QList<TSNode> pending{node};
    while (!pending.isEmpty()) {
        const TSNode current = pending.takeLast();
        if (is(current, type)) {
            found.append(current);
        }
        const QList<TSNode> children = namedChildren(current);
        for (auto it = children.crbegin(); it != children.crend(); ++it) {
            pending.append(*it);
        }
    }
    return found;
}

int lineStart(const QString& text, int position) {
    const qsizetype newline = text.lastIndexOf(u'\n', std::max(0, position - 1));
    return position == 0 ? 0 : static_cast<int>(newline + 1);
}

int lineEnd(const QString& text, int position) {
    const qsizetype newline = text.indexOf(u'\n', position);
    return newline < 0 ? static_cast<int>(text.size()) : static_cast<int>(newline);
}

QString indentAt(const QString& text, int position) {
    const int start = lineStart(text, position);
    int end = start;
    while (end < text.size() && (text[end] == u' ' || text[end] == u'\t')) {
        ++end;
    }
    return text.mid(start, end - start);
}

QString linesOf(const QString& text, TSNode node) {
    const int start = lineStart(text, startOf(node));
    return text.mid(start, endOf(node) - start);
}

QString reindent(const QString& lines, const QString& from, const QString& to) {
    QStringList result;
    for (const QString& line : lines.split(u'\n')) {
        if (line.trimmed().isEmpty()) {
            result.append(QString());
        } else if (line.startsWith(from)) {
            result.append(to + line.mid(from.size()));
        } else {
            result.append(to + line.trimmed());
        }
    }
    return result.join(u'\n');
}

QString parenthesized(const QString& text, TSNode node) {
    const QString source = textOf(text, node);
    static const char* const kLoose[] = {"boolean_operator", "conditional_expression", "lambda", "not_operator",
                                         "comparison_operator", "named_expression"};
    for (const char* type : kLoose) {
        if (is(node, type)) {
            return u'(' + source + u')';
        }
    }
    return source;
}

QString negated(const QString& text, TSNode node) {
    if (is(node, "not_operator")) {
        TSNode argument = field(node, "argument");
        if (is(argument, "parenthesized_expression") && ts_node_named_child_count(argument) == 1) {
            argument = ts_node_named_child(argument, 0);
        }
        return textOf(text, argument);
    }
    return QStringLiteral("not ") + parenthesized(text, node);
}

IntentionOffer offer(const char* id, const QString& title, QList<SourceEdit> edits, int caret) {
    IntentionOffer result;
    result.id = QString::fromLatin1(id);
    result.title = title;
    result.edits = std::move(edits);
    result.caret = caret;
    return result;
}

}  // namespace py

}  // namespace je
