// 參數相關的意圖動作：docstring、參數型別、**kwargs、關鍵字引數名、變數型別註解。
// Parameter intentions: docstrings, parameter types, **kwargs, keyword argument names and variable annotations.

#include "syntax/PythonNodes.h"

#include <QCoreApplication>
#include <QRegularExpression>

namespace je::py {

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("PythonIntentions", text);
}

TSNode functionHeaderAt(const Input& in) {
    const TSNode function = ancestor(in.node, {"function_definition"});
    return isNull(function) || in.position > startOf(field(function, "body")) ? TSNode{} : function;
}

bool isMethod(TSNode function) {
    TSNode outer = is(ts_node_parent(function), "decorated_definition") ? ts_node_parent(function) : function;
    return is(ts_node_parent(outer), "block") && is(ts_node_parent(ts_node_parent(outer)), "class_definition");
}

QString parameterName(const QString& text, TSNode parameter) {
    if (is(parameter, "identifier")) {
        return textOf(text, parameter);
    }
    const TSNode name = field(parameter, "name");
    if (!isNull(name)) {
        return textOf(text, name);
    }
    for (const TSNode child : namedChildren(parameter)) {
        if (is(child, "identifier") || is(child, "list_splat_pattern") || is(child, "dictionary_splat_pattern")) {
            return parameterName(text, child);
        }
    }
    return {};
}

QStringList docstringParameters(const QString& text, TSNode function) {
    QStringList names;
    for (const TSNode parameter : namedChildren(field(function, "parameters"))) {
        const QString name = parameterName(text, parameter);
        if (!name.isEmpty()) {
            names.append(name);
        }
    }
    if (isMethod(function) && !names.isEmpty() && (names.first() == u"self" || names.first() == u"cls")) {
        names.removeFirst();
    }
    return names;
}

bool returnsValue(TSNode function) {
    for (const TSNode statement : descendants(field(function, "body"), "return_statement")) {
        if (ts_node_named_child_count(statement) > 0) {
            return true;
        }
    }
    return false;
}

QStringList stubLines(const QStringList& parameters, bool returns, const QString& style) {
    QStringList lines = {QString()};
    if (style == u"google") {
        if (!parameters.isEmpty()) {
            lines << QStringLiteral("Args:");
            for (const QString& name : parameters) {
                lines << QStringLiteral("    ") + name + u':';
            }
        }
        if (returns) {
            lines << QString() << QStringLiteral("Returns:") << QString();
        }
    } else if (style == u"numpy") {
        if (!parameters.isEmpty()) {
            lines << QString() << QStringLiteral("Parameters") << QStringLiteral("----------") << parameters;
        }
        if (returns) {
            lines << QString() << QStringLiteral("Returns") << QStringLiteral("-------") << QString();
        }
    } else if (style != u"plain") {
        for (const QString& name : parameters) {
            lines << QStringLiteral(":param ") + name + u':';
        }
        if (returns) {
            lines << QStringLiteral(":return:");
        }
    }
    return lines;
}

// docstring 骨架，從開頭的 """ 到結尾的 """；每行前面加 indent / The stub from the opening to the closing """.
QString stubText(const QString& text, TSNode function, const QString& indent, const QString& style, bool indentSummary) {
    QString result = QStringLiteral("\"\"\"");
    const QStringList lines = stubLines(docstringParameters(text, function), returnsValue(function), style);
    for (qsizetype i = 0; i < lines.size(); ++i) {
        // 第一行是摘要：按 Enter 產生時游標停在那裡，所以帶縮排 / The first line is the summary, where Enter leaves the caret.
        const bool keepIndent = i == 0 && indentSummary;
        result += u'\n' + (lines[i].isEmpty() && !keepIndent ? QString() : indent + lines[i]);
    }
    return result + u'\n' + indent + QStringLiteral("\"\"\"");
}

TSNode docstringOf(TSNode function) {
    const TSNode body = field(function, "body");
    const TSNode first = ts_node_named_child_count(body) > 0 ? ts_node_named_child(body, 0) : TSNode{};
    const TSNode value = is(first, "expression_statement") ? ts_node_named_child(first, 0) : TSNode{};
    return is(value, "string") ? value : TSNode{};
}

IntentionOffer signatureOffer(const QList<SourceEdit>& edits) {
    // 選取第一個待填型別，直接輸入即可取代 / Select the first placeholder so typing replaces it.
    const SourceEdit& first = edits.first();
    const QString placeholder = QStringLiteral("object");
    const int offset = static_cast<int>(first.text.indexOf(placeholder));
    IntentionOffer result = offer("PyAnnotateFunction", tr("Annotate function signature"), edits);
    if (offset >= 0) {
        result.caret = first.start + offset;
        result.selectionLength = static_cast<int>(placeholder.size());
    }
    return result;
}

Offer annotateSignature(const Input& in) {
    const TSNode function = functionHeaderAt(in);
    if (isNull(function) || in.position >= startOf(field(function, "body"))) {
        return std::nullopt;
    }
    const TSNode parameters = field(function, "parameters");
    if (isNull(parameters) || ts_node_has_error(parameters)) {
        return std::nullopt;
    }
    // 舊式型別註解不與行內標註混用 / Do not mix legacy type comments with inline annotations.
    static const QRegularExpression typeComment(QStringLiteral(R"(#\s*type\s*:)"));
    const int start = startOf(parameters);
    if (typeComment.match(in.text.mid(start, startOf(field(function, "body")) - start)).hasMatch()) {
        return std::nullopt;
    }

    QList<SourceEdit> edits;
    bool receiver = isMethod(function);
    for (const TSNode parameter : namedChildren(parameters)) {
        if (is(parameter, "comment")) {
            continue;
        }
        const TSNode name = is(parameter, "default_parameter") ? field(parameter, "name") : parameter;
        const bool skip = receiver && (textOf(in.text, name) == u"self" || textOf(in.text, name) == u"cls");
        receiver = false;
        if (skip || !(is(name, "identifier") || is(name, "list_splat_pattern") || is(name, "dictionary_splat_pattern"))) {
            continue;
        }
        const int at = endOf(name);
        if (is(parameter, "default_parameter") && startOf(field(parameter, "value")) == at + 1) {
            edits.append({at, at + 1, QStringLiteral(": object = ")});
        } else {
            edits.append({at, at, QStringLiteral(": object")});
        }
    }
    if (isNull(field(function, "return_type"))) {
        const int at = endOf(parameters);
        const bool init = isMethod(function) && textOf(in.text, field(function, "name")) == u"__init__";
        edits.append({at, at, init ? QStringLiteral(" -> None") : QStringLiteral(" -> object")});
    }
    if (edits.isEmpty()) {
        return std::nullopt;
    }
    return signatureOffer(edits);
}

Offer generateDocstring(const Input& in) {
    const TSNode function = functionHeaderAt(in);
    if (isNull(function) || !isNull(docstringOf(function))) {
        return std::nullopt;
    }
    const TSNode body = field(function, "body");
    const QString indent = indentAt(in.text, startOf(body));
    if (lineStart(in.text, startOf(body)) == lineStart(in.text, startOf(function))) {
        return std::nullopt;
    }
    const int at = lineStart(in.text, startOf(body));
    const QString stub = indent + stubText(in.text, function, indent, in.context.docstringStyle, false) + u'\n';
    return offer("PyGenerateDocstring", tr("Insert documentation string stub"), {{at, at, stub}},
                 at + static_cast<int>(indent.size()) + 3);
}

Offer specifyTypeInDocstring(const Input& in) {
    const TSNode parameters = ancestor(in.node, {"parameters"});
    const TSNode function = isNull(parameters) ? TSNode{} : ts_node_parent(parameters);
    if (!is(in.node, "identifier") || !is(function, "function_definition") || in.context.docstringStyle != u"rest") {
        return std::nullopt;
    }
    const QString name = textOf(in.text, in.node);
    const TSNode body = field(function, "body");
    const QString indent = indentAt(in.text, startOf(body));
    const QString line = QStringLiteral(":type ") + name + QStringLiteral(": ");
    const TSNode docstring = docstringOf(function);
    if (isNull(docstring)) {
        const int at = lineStart(in.text, startOf(body));
        const QString inserted = indent + QStringLiteral("\"\"\"\n") + indent + line + u'\n' + indent + QStringLiteral("\"\"\"\n");
        return offer("SpecifyTypeInDocstring", tr("Specify type for parameter in docstring"), {{at, at, inserted}},
                     at + static_cast<int>(inserted.indexOf(line) + line.size()));
    }
    const int closing = endOf(docstring) - 3;
    if (textOf(in.text, docstring).contains(QStringLiteral(":type ") + name + u':')
        || in.text.mid(lineStart(in.text, closing), closing - lineStart(in.text, closing)).trimmed().size() > 0) {
        return std::nullopt;
    }
    const int at = lineStart(in.text, closing);
    return offer("SpecifyTypeInDocstring", tr("Specify type for parameter in docstring"),
                 {{at, at, indent + line + u'\n'}}, at + static_cast<int>(indent.size() + line.size()));
}

// **kwargs 在函式裡被讀取的方式 / How a function body reads its **kwargs.
struct KwargsUse {
    TSNode node{};
    QString key;
    QString defaultValue;
    bool hasDefault = false;
};

std::optional<KwargsUse> kwargsUse(const QString& text, TSNode identifier, const QString& kwargs) {
    const TSNode parent = ts_node_parent(identifier);
    const auto keyOf = [&text](TSNode literal) {
        const QString source = textOf(text, literal);
        return is(literal, "string") && source.size() >= 2 ? source.mid(1, source.size() - 2) : QString();
    };
    if (is(parent, "subscript") && ts_node_eq(field(parent, "value"), identifier)) {
        return KwargsUse{parent, keyOf(field(parent, "subscript")), {}, false};
    }
    const TSNode call = ts_node_parent(parent);
    if (is(parent, "attribute") && textOf(text, field(parent, "attribute")) == u"get" && is(call, "call")) {
        const QList<TSNode> arguments = namedChildren(field(call, "arguments"));
        if (!arguments.isEmpty() && arguments.size() <= 2) {
            return KwargsUse{call, keyOf(arguments.first()),
                             arguments.size() == 2 ? textOf(text, arguments[1]) : QStringLiteral("None"), true};
        }
    }
    Q_UNUSED(kwargs)
    return std::nullopt;
}

Offer variadicToParameters(const Input& in) {
    const TSNode function = functionHeaderAt(in);
    TSNode splat{};
    for (const TSNode parameter : isNull(function) ? QList<TSNode>() : namedChildren(field(function, "parameters"))) {
        splat = is(parameter, "dictionary_splat_pattern") ? parameter : splat;
    }
    if (isNull(splat)) {
        return std::nullopt;
    }
    const QString kwargs = parameterName(in.text, splat);
    QList<SourceEdit> edits;
    QStringList added;
    bool otherUses = false;
    for (const TSNode identifier : descendants(field(function, "body"), "identifier")) {
        if (textOf(in.text, identifier) != kwargs) {
            continue;
        }
        const std::optional<KwargsUse> use = kwargsUse(in.text, identifier, kwargs);
        if (!use || use->key.isEmpty() || use->key.contains(u' ')) {
            otherUses = true;
            continue;
        }
        const QString parameter = use->hasDefault ? use->key + u'=' + use->defaultValue : use->key;
        if (!added.contains(parameter) && !added.contains(use->key)) {
            added.append(parameter);
        }
        edits.append({startOf(use->node), endOf(use->node), use->key});
    }
    if (added.isEmpty()) {
        return std::nullopt;
    }
    edits.append({startOf(splat), endOf(splat), added.join(QStringLiteral(", ")) + (otherUses ? QStringLiteral(", ") + textOf(in.text, splat) : QString())});
    return offer("ConvertVariadicParam", tr("Convert variadic parameter to normal parameters"), edits);
}

}  // namespace

QList<Offer> docstringIntentions(const Input& in) {
    return {annotateSignature(in), generateDocstring(in), specifyTypeInDocstring(in), variadicToParameters(in)};
}

Offer docstringOnEnter(const Input& in, const QString& style) {
    const int start = lineStart(in.text, in.position);
    const QString line = in.text.mid(start, lineEnd(in.text, in.position) - start).trimmed();
    if (line.size() < 3 || line.size() > 6 || line.count(u'"') != line.size()) {
        return std::nullopt;
    }
    const TSNode function = ancestor(in.node, {"function_definition"});
    const TSNode docstring = isNull(function) ? TSNode{} : docstringOf(function);
    if (isNull(docstring) || lineStart(in.text, startOf(docstring)) != start) {
        return std::nullopt;
    }
    const QString indent = indentAt(in.text, start);
    const QString stub = indent + stubText(in.text, function, indent, style, true);
    const int end = lineEnd(in.text, in.position);
    const int caret = start + static_cast<int>(stub.indexOf(u'\n') + 1 + indent.size());
    return offer("PyGenerateDocstring", tr("Insert documentation string stub"), {{start, end, stub}}, caret);
}

}  // namespace je::py

namespace je {

std::optional<IntentionOffer> docstringOnEnter(const QString& text, int position, const QString& style) {
    // 剛打的 """ 還沒有結尾，語法樹會把後面全部當成字串：把這一行補成完整的空 docstring 再解析
    // The """ just typed has no end yet, so the tree would treat everything after it as a string: close
    // it as an empty docstring on this line and parse that instead.
    const int start = py::lineStart(text, position);
    const int end = py::lineEnd(text, position);
    const QString indent = py::indentAt(text, position);
    QString closed = text;
    closed.replace(start, end - start, indent + QStringLiteral("\"\"\"\"\"\""));
    const PythonTree tree = parsePython(closed);
    const IntentionContext context;
    const int probe = start + static_cast<int>(indent.size());
    const py::Input input{closed, probe, py::nodeAt(tree.get(), probe), context, ts_tree_root_node(tree.get())};
    std::optional<IntentionOffer> result = py::docstringOnEnter(input, style);
    if (result) {
        result->edits.first().end = end;
    }
    return result;
}

QStringList keywordParameterNames(const QStringList& labels) {
    QStringList names;
    for (const QString& label : labels) {
        const QString name = label.section(u':', 0, 0).section(u'=', 0, 0).trimmed();
        if (name == u"/") {
            // 只能照位置傳的參數保留位置、但不能命名 / Positional-only parameters keep their slot but take no name.
            for (QString& earlier : names) {
                earlier.clear();
            }
            continue;
        }
        if (name.startsWith(u'*')) {
            break;
        }
        names.append(name);
    }
    return names;
}

}  // namespace je

namespace je {

namespace {

TSNode callAt(const TSTree* tree, const QString& text, int position, QList<TSNode>* arguments) {
    Q_UNUSED(text)
    const TSNode call = tree == nullptr ? TSNode{} : py::ancestor(py::nodeAt(tree, position), {"call"});
    if (py::isNull(call) || !py::is(py::field(call, "arguments"), "argument_list")) {
        return TSNode{};
    }
    for (const TSNode argument : py::namedChildren(py::field(call, "arguments"))) {
        if (!py::is(argument, "comment")) {
            arguments->append(argument);
        }
    }
    return call;
}

QString keywordTr(const char* text) {
    return QCoreApplication::translate("PythonIntentions", text);
}

}  // namespace

std::optional<IntentionOffer> addKeywordArgumentNames(const TSTree* tree, const QString& text, int position,
                                                      const QStringList& parameters) {
    QList<TSNode> arguments;
    if (py::isNull(callAt(tree, text, position, &arguments))) {
        return std::nullopt;
    }
    QList<SourceEdit> edits;
    for (qsizetype i = 0; i < arguments.size() && i < parameters.size(); ++i) {
        const TSNode argument = arguments[i];
        if (py::is(argument, "keyword_argument") || py::is(argument, "list_splat") || py::is(argument, "dictionary_splat")) {
            break;
        }
        if (!parameters[i].isEmpty()) {
            edits.append({py::startOf(argument), py::startOf(argument), parameters[i] + u'='});
        }
    }
    if (edits.isEmpty()) {
        return std::nullopt;
    }
    return py::offer("PyAddKeywordArgumentNames", keywordTr("Add names to call arguments"), edits);
}

std::optional<IntentionOffer> removeKeywordArgumentNames(const TSTree* tree, const QString& text, int position,
                                                         const QStringList& parameters) {
    QList<TSNode> arguments;
    if (py::isNull(callAt(tree, text, position, &arguments))) {
        return std::nullopt;
    }
    QList<SourceEdit> edits;
    // 關鍵字引數照參數順序排時才能拿掉名字；第一個對不上的就停 / Names can go only while they follow the parameter order.
    for (qsizetype i = 0; i < arguments.size() && i < parameters.size(); ++i) {
        const TSNode argument = arguments[i];
        if (!py::is(argument, "keyword_argument")) {
            continue;
        }
        if (py::textOf(text, py::field(argument, "name")) != parameters[i] || parameters[i].isEmpty()) {
            break;
        }
        edits.append({py::startOf(argument), py::startOf(py::field(argument, "value")), QString()});
    }
    if (edits.isEmpty()) {
        return std::nullopt;
    }
    return py::offer("PyRemoveKeywordArgumentNames", keywordTr("Remove names from call arguments"), edits);
}

std::optional<QString> hoverVariableType(const QString& hover) {
    static const QRegularExpression pattern(
        QStringLiteral(R"re(\((?:variable|constant|parameter)\)\s+[A-Za-z_]\w*\s*:\s*([^\n`]+))re"));
    const QRegularExpressionMatch match = pattern.match(hover);
    const QString type = match.hasMatch() ? match.captured(1).trimmed() : QString();
    if (type.isEmpty() || type.contains(u'<') || type == u"Unknown") {
        return std::nullopt;
    }
    return type;
}

std::optional<int> annotatableVariableAt(const TSTree* tree, const QString& text, int position) {
    Q_UNUSED(text)
    // 空節點沒有所屬的樹，問它的父節點會讀到空指標 / A null node has no tree, so asking for its parent would crash.
    if (tree == nullptr) {
        return std::nullopt;
    }
    const TSNode node = py::nodeAt(tree, position);
    const TSNode assignment = py::isNull(node) ? TSNode{} : ts_node_parent(node);
    if (!py::is(node, "identifier") || !py::is(assignment, "assignment") || !ts_node_eq(py::field(assignment, "left"), node)
        || !py::isNull(py::field(assignment, "type"))) {
        return std::nullopt;
    }
    return py::startOf(node);
}

std::optional<IntentionOffer> annotateVariable(const TSTree* tree, const QString& text, int position, const QString& type) {
    const std::optional<int> start = annotatableVariableAt(tree, text, position);
    if (!start) {
        return std::nullopt;
    }
    const TSNode node = py::nodeAt(tree, position);
    return py::offer("PyAnnotateVariableType", keywordTr("Add type hint for variable '%1'").arg(py::textOf(text, node)),
                     {{py::endOf(node), py::endOf(node), QStringLiteral(": ") + type}});
}

}  // namespace je

namespace je {

std::optional<int> pythonCallArgumentsStart(const TSTree* tree, int position) {
    const TSNode call = tree == nullptr ? TSNode{} : py::ancestor(py::nodeAt(tree, position), {"call"});
    const TSNode arguments = py::isNull(call) ? TSNode{} : py::field(call, "arguments");
    if (!py::is(arguments, "argument_list") || ts_node_named_child_count(arguments) == 0) {
        return std::nullopt;
    }
    return py::startOf(arguments) + 1;
}

}  // namespace je
