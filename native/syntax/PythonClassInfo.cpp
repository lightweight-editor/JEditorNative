#include "syntax/PythonClassInfo.h"

#include "syntax/SyntaxTree.h"

#include <tree_sitter/api.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>

namespace je {

namespace {

using TreePointer = std::unique_ptr<TSTree, decltype(&ts_tree_delete)>;

QString nodeText(const QString& source, TSNode node) {
    // 以 UTF-16 解析，位元組位置是字元位置的兩倍 / Parsed as UTF-16: byte offsets are twice the character positions.
    const qsizetype start = ts_node_start_byte(node) / 2;
    const qsizetype end = ts_node_end_byte(node) / 2;
    return source.mid(start, end - start);
}

// 空節點讀型別會讀到空指標而當掉，一律當成不符 / A null node's type read dereferences null, so it never matches.
bool isType(TSNode node, const char* type) {
    return !ts_node_is_null(node) && std::strcmp(ts_node_type(node), type) == 0;
}

TreePointer parse(const QString& source) {
    TSParser* parser = ts_parser_new();
    ts_parser_set_language(parser, grammarFor(QStringLiteral("python")));
    TSTree* tree = ts_parser_parse_string_encoding(parser, nullptr, reinterpret_cast<const char*>(source.utf16()),
                                                   static_cast<std::uint32_t>(source.size() * 2), TSInputEncodingUTF16LE);
    ts_parser_delete(parser);
    return TreePointer(tree, &ts_tree_delete);
}

// 一個參數在 super() 呼叫裡的樣子；過了 * 之後要寫成 name=name
// How one parameter appears in the super() call; after a bare * it has to be name=name.
QString callArgument(const QString& source, TSNode parameter, bool& keywordOnly) {
    if (isType(parameter, "keyword_separator")) {
        keywordOnly = true;
        return {};
    }
    if (isType(parameter, "list_splat_pattern") || isType(parameter, "dictionary_splat_pattern")) {
        keywordOnly = keywordOnly || isType(parameter, "list_splat_pattern");
        return nodeText(source, parameter);
    }
    // 參數清單裡的註解也是具名節點，不是參數 / Comments inside the parameter list are named nodes too, not parameters.
    if (isType(parameter, "positional_separator") || isType(parameter, "comment")) {
        return {};
    }
    TSNode name = ts_node_child_by_field_name(parameter, "name", 4);
    if (ts_node_is_null(name)) {
        name = isType(parameter, "identifier") ? parameter : ts_node_named_child(parameter, 0);
    }
    if (isType(name, "list_splat_pattern") || isType(name, "dictionary_splat_pattern")) {
        keywordOnly = keywordOnly || isType(name, "list_splat_pattern");
        return nodeText(source, name);
    }
    const QString text = nodeText(source, name);
    return keywordOnly && !text.isEmpty() ? text + u'=' + text : text;
}

MethodInfo readMethod(const QString& source, TSNode function, const QStringList& decorators) {
    MethodInfo method;
    method.name = nodeText(source, ts_node_child_by_field_name(function, "name", 4));
    method.isAsync = nodeText(source, function).startsWith(QStringLiteral("async"));
    const TSNode parameters = ts_node_child_by_field_name(function, "parameters", 10);
    // 語法錯誤時參數可能是長度 0 的補位節點，chopped 不能超過長度 / A syntax error can leave an empty placeholder node.
    const QString parameterText = nodeText(source, parameters);
    method.parameters = parameterText.size() >= 2 ? parameterText.mid(1).chopped(1) : QString();
    const TSNode returns = ts_node_child_by_field_name(function, "return_type", 11);
    method.returnType = ts_node_is_null(returns) ? QString() : nodeText(source, returns);
    method.decorators = decorators;
    method.isAbstract = std::any_of(decorators.cbegin(), decorators.cend(),
                                    [](const QString& decorator) { return decorator.endsWith(QStringLiteral("abstractmethod")); });
    QStringList arguments;
    bool keywordOnly = false;
    bool skipReceiver = !decorators.contains(QStringLiteral("staticmethod"));
    const std::uint32_t parameterCount = ts_node_is_null(parameters) ? 0 : ts_node_named_child_count(parameters);
    for (std::uint32_t i = 0; i < parameterCount; ++i) {
        const QString argument = callArgument(source, ts_node_named_child(parameters, i), keywordOnly);
        if (argument.isEmpty()) {
            continue;
        }
        if (skipReceiver) {
            skipReceiver = false;
        } else {
            arguments.append(argument);
        }
    }
    method.callArguments = arguments.join(QStringLiteral(", "));
    return method;
}

QString leadingIndent(const QString& source, TSNode node) {
    const qsizetype start = ts_node_start_byte(node) / 2;
    const qsizetype lineStart = source.lastIndexOf(u'\n', start - 1) + 1;
    return source.mid(lineStart, start - lineStart);
}

ClassInfo readClass(const QString& source, TSNode classNode) {
    ClassInfo info;
    const TSNode name = ts_node_child_by_field_name(classNode, "name", 4);
    info.name = nodeText(source, name);
    info.line = static_cast<int>(ts_node_start_point(name).row);
    info.endLine = static_cast<int>(ts_node_end_point(classNode).row);
    const TSNode bases = ts_node_child_by_field_name(classNode, "superclasses", 12);
    for (std::uint32_t i = 0; !ts_node_is_null(bases) && i < ts_node_named_child_count(bases); ++i) {
        const TSNode base = ts_node_named_child(bases, i);
        if (!isType(base, "keyword_argument")) {
            info.bases.append(nodeText(source, base));
        }
    }
    const TSNode body = ts_node_child_by_field_name(classNode, "body", 4);
    for (std::uint32_t i = 0; i < ts_node_named_child_count(body); ++i) {
        TSNode child = ts_node_named_child(body, i);
        if (i == 0) {
            info.bodyIndent = leadingIndent(source, child);
        }
        QStringList decorators;
        if (isType(child, "decorated_definition")) {
            for (std::uint32_t d = 0; d < ts_node_named_child_count(child); ++d) {
                const TSNode part = ts_node_named_child(child, d);
                if (isType(part, "decorator")) {
                    decorators.append(nodeText(source, part).mid(1).trimmed());
                }
            }
            child = ts_node_child_by_field_name(child, "definition", 10);
        }
        if (isType(child, "function_definition")) {
            info.methods.append(readMethod(source, child, decorators));
        }
    }
    return info;
}

// 深度優先走過所有類別；visitor 回傳 true 時停止 / Visit every class depth first; stop when the visitor returns true.
bool visitClasses(TSNode node, const std::function<bool(TSNode)>& visitor) {
    if (isType(node, "class_definition") && visitor(node)) {
        return true;
    }
    for (std::uint32_t i = 0; i < ts_node_named_child_count(node); ++i) {
        if (visitClasses(ts_node_named_child(node, i), visitor)) {
            return true;
        }
    }
    return false;
}

}  // namespace

std::optional<ClassInfo> pythonClassAt(const QString& source, int line) {
    const TreePointer tree = parse(source);
    if (!tree) {
        return std::nullopt;
    }
    std::optional<TSNode> innermost;
    visitClasses(ts_tree_root_node(tree.get()), [line, &innermost](TSNode node) {
        if (static_cast<int>(ts_node_start_point(node).row) <= line && line <= static_cast<int>(ts_node_end_point(node).row)) {
            innermost = node;
        }
        return false;
    });
    return innermost ? std::optional<ClassInfo>(readClass(source, *innermost)) : std::nullopt;
}

std::optional<ClassInfo> pythonClassNamed(const QString& source, const QString& name) {
    const TreePointer tree = parse(source);
    if (!tree) {
        return std::nullopt;
    }
    std::optional<TSNode> found;
    visitClasses(ts_tree_root_node(tree.get()), [&](TSNode node) {
        if (nodeText(source, ts_node_child_by_field_name(node, "name", 4)) == name) {
            found = node;
            return true;
        }
        return false;
    });
    return found ? std::optional<ClassInfo>(readClass(source, *found)) : std::nullopt;
}

std::optional<DefinitionSpan> pythonDefinitionAt(const QString& source, int line, int column) {
    const TreePointer tree = parse(source);
    if (!tree) {
        return std::nullopt;
    }
    const TSPoint point{static_cast<std::uint32_t>(line), static_cast<std::uint32_t>(column) * 2};
    TSNode node = ts_node_named_descendant_for_point_range(ts_tree_root_node(tree.get()), point, point);
    if (!isType(node, "identifier")) {
        return std::nullopt;
    }
    const QString name = nodeText(source, node);
    // 名稱是 def／class 的名稱，或指定敘述最左邊的目標 / The name of a def or class, or the target of an assignment.
    TSNode parent = ts_node_parent(node);
    TSNode statement = parent;
    if (isType(parent, "function_definition") || isType(parent, "class_definition")) {
        if (!ts_node_eq(ts_node_child_by_field_name(parent, "name", 4), node)) {
            return std::nullopt;
        }
        const TSNode decorated = ts_node_parent(parent);
        statement = isType(decorated, "decorated_definition") ? decorated : parent;
    } else if (isType(parent, "assignment") && ts_node_eq(ts_node_child_by_field_name(parent, "left", 4), node)) {
        statement = ts_node_parent(parent);
        if (!isType(statement, "expression_statement") || isType(ts_node_child_by_field_name(parent, "right", 5), "assignment")) {
            return std::nullopt;
        }
        const qsizetype start = ts_node_start_byte(statement) / 2;
        const qsizetype end = ts_node_end_byte(statement) / 2;
        const qsizetype startColumn = ts_node_start_point(statement).column / 2;
        const auto prefix = QStringView(source).sliced(start - startColumn, startColumn);
        const auto rest = QStringView(source).sliced(end);
        const auto suffix = rest.mid(0, rest.indexOf(u'\n')).trimmed();
        if (!prefix.trimmed().isEmpty() || (!suffix.isEmpty() && !suffix.startsWith(u'#'))) {
            return std::nullopt;
        }
    } else {
        return std::nullopt;
    }
    return DefinitionSpan{name, static_cast<int>(ts_node_start_point(statement).row),
                          static_cast<int>(ts_node_end_point(statement).row)};
}

QString pythonMethodStub(const MethodInfo& method, const QString& indent, bool implement, int indentWidth) {
    QString stub;
    for (const QString& decorator : method.decorators) {
        if (!decorator.endsWith(QStringLiteral("abstractmethod"))) {
            stub += indent + u'@' + decorator + u'\n';
        }
    }
    const QString returns = method.returnType.isEmpty() ? QString() : QStringLiteral(" -> ") + method.returnType;
    stub += indent + (method.isAsync ? QStringLiteral("async def ") : QStringLiteral("def ")) + method.name + u'(' +
            method.parameters + u')' + returns + QStringLiteral(":\n");
    const QString bodyIndent = indent + QString(indentWidth, u' ');
    if (implement || method.decorators.contains(QStringLiteral("staticmethod"))) {
        return stub + bodyIndent + QStringLiteral("pass\n");
    }
    QString call = QStringLiteral("super().") + method.name;
    if (!method.decorators.contains(QStringLiteral("property"))) {
        call += u'(' + method.callArguments + u')';
    }
    return stub + bodyIndent + QStringLiteral("return ") + (method.isAsync ? QStringLiteral("await ") : QString()) + call + u'\n';
}

}  // namespace je
