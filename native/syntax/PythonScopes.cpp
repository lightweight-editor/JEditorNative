#include "syntax/PythonScopes.h"

#include <QRegularExpression>

#include <tree_sitter/api.h>

#include <cstring>

namespace je {

namespace {

constexpr int kMaxDepth = 200;

bool isType(TSNode node, const char* type) {
    return std::strcmp(ts_node_type(node), type) == 0;
}

int startRow(TSNode node) {
    return static_cast<int>(ts_node_start_point(node).row);
}

int endRow(TSNode node) {
    return static_cast<int>(ts_node_end_point(node).row);
}

// 節點文字：語法樹的位元組位移是 UTF-16 位置的兩倍 / A node's text: byte offsets are twice the UTF-16 positions.
QString nodeText(TSNode node, const QString& text) {
    const int start = static_cast<int>(ts_node_start_byte(node) / 2);
    const int end = static_cast<int>(ts_node_end_byte(node) / 2);
    return text.mid(start, end - start);
}

TSNode field(TSNode node, const char* name) {
    return ts_node_child_by_field_name(node, name, static_cast<uint32_t>(std::strlen(name)));
}

// decorated_definition 裡真正的定義 / The definition inside a decorated_definition.
TSNode definitionOf(TSNode node) {
    return isType(node, "decorated_definition") ? field(node, "definition") : node;
}

bool isDefinition(TSNode node) {
    return isType(node, "function_definition") || isType(node, "class_definition");
}

void collectChain(TSNode node, const QString& text, int line, int depth, QList<ScopeHeader>& chain) {
    if (depth > kMaxDepth) {
        return;
    }
    const uint32_t count = ts_node_named_child_count(node);
    for (uint32_t i = 0; i < count; ++i) {
        const TSNode child = ts_node_named_child(node, i);
        if (startRow(child) > line || endRow(child) < line) {
            continue;
        }
        const TSNode definition = definitionOf(child);
        const bool defines = !ts_node_is_null(definition) && isDefinition(definition);
        if (defines && line >= startRow(definition)) {
            chain.append({startRow(definition), endRow(definition), nodeText(field(definition, "name"), text),
                          isType(definition, "class_definition")});
        }
        // 有裝飾器時往定義本身裡面找，同一個定義才不會算兩次
        // With decorators, descend into the definition itself, so the same definition is not counted twice.
        collectChain(defines ? definition : child, text, line, depth + 1, chain);
        return;
    }
}

QList<TSNode> definitionsIn(TSNode block) {
    QList<TSNode> nodes;
    const uint32_t count = ts_node_named_child_count(block);
    for (uint32_t i = 0; i < count; ++i) {
        const TSNode child = ts_node_named_child(block, i);
        const TSNode definition = definitionOf(child);
        if (!ts_node_is_null(definition) && isDefinition(definition)) {
            nodes.append(child);
        }
    }
    return nodes;
}

bool isMainCheck(TSNode node, const QString& text) {
    static const QRegularExpression pattern(
        QStringLiteral(R"re(^__name__\s*==\s*['"]__main__['"]$|^['"]__main__['"]\s*==\s*__name__$)re"));
    return isType(node, "if_statement") && pattern.match(nodeText(field(node, "condition"), text).trimmed()).hasMatch();
}

bool derivesFromTestCase(TSNode cls, const QString& text) {
    const TSNode bases = field(cls, "superclasses");
    return !ts_node_is_null(bases) && nodeText(bases, text).contains(QStringLiteral("TestCase"));
}

void addClassMarkers(TSNode cls, const QString& text, bool isTestFile, QList<RunMarker>& markers) {
    const QString name = nodeText(field(cls, "name"), text);
    const bool unittestClass = derivesFromTestCase(cls, text);
    if (!unittestClass && !(isTestFile && name.startsWith(QStringLiteral("Test")))) {
        return;
    }
    QList<RunMarker> methods;
    for (const TSNode child : definitionsIn(field(cls, "body"))) {
        const TSNode method = definitionOf(child);
        const QString methodName = nodeText(field(method, "name"), text);
        if (isType(method, "function_definition") && methodName.startsWith(QStringLiteral("test"))) {
            methods.append({startRow(method), RunMarker::Kind::TestFunction, methodName, name + QStringLiteral("::") + methodName});
        }
    }
    if (!methods.isEmpty()) {
        markers.append({startRow(cls), RunMarker::Kind::TestClass, name, name});
        markers.append(methods);
    }
}

}  // namespace

QList<ScopeHeader> pythonScopeChain(const TSTree* tree, const QString& text, int line) {
    QList<ScopeHeader> chain;
    if (tree != nullptr) {
        collectChain(ts_tree_root_node(tree), text, line, 0, chain);
    }
    return chain;
}

QList<int> pythonDefinitionLines(const TSTree* tree) {
    QList<int> lines;
    if (tree == nullptr) {
        return lines;
    }
    for (const TSNode child : definitionsIn(ts_tree_root_node(tree))) {
        lines.append(startRow(child));
        const TSNode definition = definitionOf(child);
        if (isType(definition, "class_definition")) {
            for (const TSNode member : definitionsIn(field(definition, "body"))) {
                lines.append(startRow(member));
            }
        }
    }
    return lines;
}

QList<RunMarker> pythonRunMarkers(const TSTree* tree, const QString& text, bool isTestFile) {
    QList<RunMarker> markers;
    if (tree == nullptr) {
        return markers;
    }
    const TSNode root = ts_tree_root_node(tree);
    const uint32_t count = ts_node_named_child_count(root);
    for (uint32_t i = 0; i < count; ++i) {
        const TSNode child = ts_node_named_child(root, i);
        const TSNode definition = definitionOf(child);
        if (isMainCheck(child, text)) {
            markers.append({startRow(child), RunMarker::Kind::Main, QStringLiteral("__main__"), QString()});
        } else if (!ts_node_is_null(definition) && isType(definition, "class_definition")) {
            addClassMarkers(definition, text, isTestFile, markers);
        } else if (isTestFile && !ts_node_is_null(definition) && isType(definition, "function_definition")) {
            const QString name = nodeText(field(definition, "name"), text);
            if (name.startsWith(QStringLiteral("test"))) {
                markers.append({startRow(definition), RunMarker::Kind::TestFunction, name, name});
            }
        }
    }
    return markers;
}

}  // namespace je
