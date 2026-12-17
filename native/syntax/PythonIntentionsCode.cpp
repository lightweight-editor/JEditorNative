// 程式碼結構的意圖動作：集合常值、dict、lambda、property、staticmethod、型別註解、docstring、**kwargs。
// Code-structure intentions: collection literals, dict, lambda, property, staticmethod, type comments,
// docstrings and **kwargs.

#include "syntax/PythonNodes.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QSet>

namespace je::py {

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("PythonIntentions", text);
}

QString indentStep(const QString& indent) {
    return indent + QString(kIndentWidth, u' ');
}

QStringList itemTexts(const QString& text, TSNode node) {
    QStringList items;
    for (const TSNode item : namedChildren(node)) {
        if (!is(item, "comment")) {
            items.append(textOf(text, item));
        }
    }
    return items;
}

QString collectionText(const QString& kind, const QStringList& items) {
    const QString joined = items.join(QStringLiteral(", "));
    if (kind == u"list") {
        return u'[' + joined + u']';
    }
    if (kind == u"tuple") {
        return u'(' + joined + (items.size() == 1 ? QStringLiteral(",)") : QStringLiteral(")"));
    }
    return items.isEmpty() ? QStringLiteral("set()") : u'{' + joined + u'}';
}

QList<Offer> convertCollection(const Input& in) {
    const TSNode node = ancestor(in.node, {"list", "tuple", "set"});
    if (isNull(node)) {
        return {};
    }
    const QString kind = QString::fromLatin1(ts_node_type(node));
    const QStringList items = itemTexts(in.text, node);
    static const struct {
        const char* kind;
        const char* id;
        const char* title;
    } kTargets[] = {{"list", "PyConvertLiteralToList", QT_TR_NOOP("Convert to list")},
                    {"tuple", "PyConvertLiteralToTuple", QT_TR_NOOP("Convert to tuple")},
                    {"set", "PyConvertLiteralToSet", QT_TR_NOOP("Convert to set")}};
    QList<Offer> offers;
    for (const auto& target : kTargets) {
        if (kind != QLatin1StringView(target.kind)) {
            offers.append(offer(target.id, tr(target.title),
                                {{startOf(node), endOf(node), collectionText(QLatin1StringView(target.kind), items)}}));
        }
    }
    return offers;
}

bool isIdentifierKey(const QString& key) {
    static const QRegularExpression identifier(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    static const QSet<QString> keywords = {"False", "None", "True", "and", "as", "assert", "async", "await", "break",
                                           "class", "continue", "def", "del", "elif", "else", "except", "finally", "for",
                                           "from", "global", "if", "import", "in", "is", "lambda", "nonlocal", "not",
                                           "or", "pass", "raise", "return", "try", "while", "with", "yield"};
    return identifier.match(key).hasMatch() && !keywords.contains(key);
}

Offer dictCallToLiteral(const Input& in) {
    const TSNode call = ancestor(in.node, {"call"});
    if (isNull(call) || textOf(in.text, field(call, "function")) != u"dict") {
        return std::nullopt;
    }
    QStringList pairs;
    for (const TSNode argument : namedChildren(field(call, "arguments"))) {
        if (!is(argument, "keyword_argument")) {
            return std::nullopt;
        }
        pairs.append(u'"' + textOf(in.text, field(argument, "name")) + QStringLiteral("\": ")
                     + textOf(in.text, field(argument, "value")));
    }
    return offer("PyDictConstructorToLiteralForm", tr("Replace dict() call with dictionary literal"),
                 {{startOf(call), endOf(call), u'{' + pairs.join(QStringLiteral(", ")) + u'}'}});
}

Offer dictLiteralToCall(const Input& in) {
    const TSNode dictionary = ancestor(in.node, {"dictionary"});
    if (isNull(dictionary)) {
        return std::nullopt;
    }
    QStringList arguments;
    for (const TSNode pair : namedChildren(dictionary)) {
        const TSNode key = field(pair, "key");
        const QString keyText = textOf(in.text, key);
        const QString name = keyText.mid(1, keyText.size() - 2);
        if (!is(pair, "pair") || !is(key, "string") || keyText.size() < 2 || !(keyText[0] == u'"' || keyText[0] == u'\'')
            || !isIdentifierKey(name)) {
            return std::nullopt;
        }
        arguments.append(name + u'=' + textOf(in.text, field(pair, "value")));
    }
    return offer("PyDictLiteralFormToConstructor", tr("Replace dictionary literal with dict() call"),
                 {{startOf(dictionary), endOf(dictionary), QStringLiteral("dict(") + arguments.join(QStringLiteral(", ")) + u')'}});
}

Offer lambdaToFunction(const Input& in) {
    const TSNode lambda = ancestor(in.node, {"lambda"});
    const TSNode assignment = isNull(lambda) ? TSNode{} : ts_node_parent(lambda);
    if (!is(assignment, "assignment") || !is(field(assignment, "left"), "identifier")
        || !is(ts_node_parent(assignment), "expression_statement")) {
        return std::nullopt;
    }
    const TSNode statement = ts_node_parent(assignment);
    const TSNode parameters = field(lambda, "parameters");
    const QString text = QStringLiteral("def ") + textOf(in.text, field(assignment, "left")) + u'('
                         + (isNull(parameters) ? QString() : textOf(in.text, parameters)) + QStringLiteral("):\n")
                         + indentStep(indentAt(in.text, startOf(statement))) + QStringLiteral("return ")
                         + textOf(in.text, field(lambda, "body"));
    return offer("PyConvertLambdaToFunction", tr("Convert lambda to function"), {{startOf(statement), endOf(statement), text}});
}

// 類別裡的函式定義（含裝飾器的外層節點）/ A function defined in a class, with its decorated wrapper.
struct Method {
    TSNode function{};
    TSNode outer{};
    TSNode classNode{};
};

std::optional<Method> methodAt(const Input& in) {
    const TSNode function = ancestor(in.node, {"function_definition"});
    if (isNull(function) || in.position > startOf(field(function, "body"))) {
        return std::nullopt;
    }
    const TSNode outer = is(ts_node_parent(function), "decorated_definition") ? ts_node_parent(function) : function;
    const TSNode block = ts_node_parent(outer);
    const TSNode classNode = is(block, "block") ? ts_node_parent(block) : TSNode{};
    if (!is(classNode, "class_definition")) {
        return std::nullopt;
    }
    return Method{function, outer, classNode};
}

Offer methodToProperty(const Input& in) {
    const std::optional<Method> method = methodAt(in);
    if (!method || ts_node_named_child_count(field(method->function, "parameters")) != 1
        || textOf(in.text, method->outer).contains(QStringLiteral("@property"))) {
        return std::nullopt;
    }
    const QString name = textOf(in.text, field(method->function, "name"));
    QList<SourceEdit> edits = {{startOf(method->outer), startOf(method->outer),
                                QStringLiteral("@property\n") + indentAt(in.text, startOf(method->outer))}};
    // 這個檔案裡的 x.name() 都改成 x.name / Every x.name() in this file becomes x.name.
    for (const TSNode call : descendants(in.root, "call")) {
        const TSNode function = field(call, "function");
        if (is(function, "attribute") && textOf(in.text, field(function, "attribute")) == name
            && ts_node_named_child_count(field(call, "arguments")) == 0) {
            edits.append({endOf(function), endOf(call), QString()});
        }
    }
    return offer("PyConvertMethodToProperty", tr("Convert method to property"), edits);
}

Offer staticMethodToFunction(const Input& in) {
    const std::optional<Method> method = methodAt(in);
    if (!method || method->outer.id == method->function.id) {
        return std::nullopt;
    }
    QStringList keptDecorators;
    bool isStatic = false;
    for (const TSNode decorator : namedChildren(method->outer)) {
        if (is(decorator, "decorator")) {
            const QString text = textOf(in.text, decorator);
            isStatic = isStatic || text == u"@staticmethod";
            if (text != u"@staticmethod") {
                keptDecorators.append(text);
            }
        }
    }
    if (!isStatic) {
        return std::nullopt;
    }
    const QString name = textOf(in.text, field(method->function, "name"));
    const QString className = textOf(in.text, field(method->classNode, "name"));
    const QString memberIndent = indentAt(in.text, startOf(method->outer));
    const QString classIndent = indentAt(in.text, startOf(method->classNode));
    QString moved = reindent(linesOf(in.text, method->function), memberIndent, classIndent);
    for (auto it = keptDecorators.crbegin(); it != keptDecorators.crend(); ++it) {
        moved.prepend(classIndent + *it + u'\n');
    }
    const int removeFrom = lineStart(in.text, startOf(method->outer));
    const int removeTo = std::min(static_cast<int>(in.text.size()), lineEnd(in.text, endOf(method->outer)) + 1);
    QList<SourceEdit> edits = {{removeFrom, removeTo, QString()},
                               {endOf(method->classNode), endOf(method->classNode), QStringLiteral("\n\n\n") + moved}};
    for (const TSNode attribute : descendants(in.root, "attribute")) {
        const QString object = textOf(in.text, field(attribute, "object"));
        if (textOf(in.text, field(attribute, "attribute")) == name && (object == className || object == u"self")) {
            edits.append({startOf(attribute), endOf(attribute), name});
        }
    }
    return offer("PyConvertStaticMethodToFunction", tr("Convert static method to function"), edits);
}

Offer typeCommentToAnnotation(const Input& in) {
    const TSNode statement = ancestor(in.node, {"expression_statement"});
    const TSNode assignment = isNull(statement) ? TSNode{} : ts_node_named_child(statement, 0);
    const TSNode comment = isNull(statement) ? TSNode{} : ts_node_next_named_sibling(statement);
    static const QRegularExpression typeComment(QStringLiteral(R"re(^#\s*type:\s*(.+?)\s*$)re"));
    const QRegularExpressionMatch match = typeComment.match(textOf(in.text, comment));
    if (!is(assignment, "assignment") || !is(comment, "comment") || !match.hasMatch()
        || !is(field(assignment, "left"), "identifier") || !isNull(field(assignment, "type"))
        || lineStart(in.text, startOf(comment)) != lineStart(in.text, startOf(statement))) {
        return std::nullopt;
    }
    const TSNode left = field(assignment, "left");
    return offer("PyConvertTypeCommentToVariableAnnotation", tr("Convert type comment to variable annotation"),
                 {{endOf(left), endOf(left), QStringLiteral(": ") + match.captured(1)}, {endOf(statement), endOf(comment), QString()}});
}

// 游標所在的敘述（父節點是 block 或 module）/ The statement holding the caret (its parent is a block or the module).
TSNode statementAt(TSNode node) {
    while (!isNull(node) && !is(ts_node_parent(node), "block") && !is(ts_node_parent(node), "module")) {
        node = ts_node_parent(node);
    }
    return node;
}

Offer typeAssertion(const Input& in) {
    if (!is(in.node, "identifier") || is(ts_node_parent(in.node), "function_definition")
        || is(ts_node_parent(in.node), "class_definition") || is(ts_node_parent(in.node), "keyword_argument")) {
        return std::nullopt;
    }
    const TSNode statement = statementAt(in.node);
    if (isNull(statement)) {
        return std::nullopt;
    }
    const QString indent = indentAt(in.text, startOf(statement));
    const QString inserted = QStringLiteral("assert isinstance(") + textOf(in.text, in.node) + QStringLiteral(", )\n") + indent;
    const int at = startOf(statement);
    return offer("TypeAssertion", tr("Insert type assertion"), {{at, at, inserted}},
                 at + static_cast<int>(inserted.indexOf(QStringLiteral(", )")) + 2));
}

}  // namespace

QList<Offer> docstringIntentions(const Input& in);

QList<Offer> codeIntentions(const Input& in) {
    QList<Offer> offers = convertCollection(in);
    offers << dictCallToLiteral(in) << dictLiteralToCall(in) << lambdaToFunction(in) << methodToProperty(in)
           << staticMethodToFunction(in) << typeCommentToAnnotation(in) << typeAssertion(in);
    offers.append(docstringIntentions(in));
    return offers;
}

}  // namespace je::py
