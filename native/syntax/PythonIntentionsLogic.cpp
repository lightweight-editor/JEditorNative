// 比較、布林與控制流程的意圖動作 / Intentions for comparisons, booleans and control flow.

#include "syntax/PythonNodes.h"

#include <QCoreApplication>
#include <QHash>

namespace je::py {

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("PythonIntentions", text);
}

QString indentStep(const QString& indent) {
    return indent + QString(kIndentWidth, u' ');
}

// 只有兩個運算元的比較：運算子、左、右 / A comparison with exactly two operands: operator, left, right.
struct Comparison {
    TSNode node{};
    TSNode left{};
    TSNode right{};
    QString op;
};

std::optional<Comparison> comparisonAt(const Input& in) {
    const TSNode node = ancestor(in.node, {"comparison_operator"});
    if (isNull(node) || ts_node_named_child_count(node) != 2) {
        return std::nullopt;
    }
    const TSNode left = ts_node_named_child(node, 0);
    const TSNode right = ts_node_named_child(node, 1);
    const QString op = in.text.mid(endOf(left), startOf(right) - endOf(left)).simplified();
    return Comparison{node, left, right, op};
}

Offer flipComparison(const Input& in) {
    static const QHash<QString, QString> kFlipped = {{"<", ">"},   {">", "<"},   {"<=", ">="}, {">=", "<="},
                                                     {"==", "=="}, {"!=", "!="}, {"is", "is"}, {"is not", "is not"}};
    const std::optional<Comparison> c = comparisonAt(in);
    if (!c || !kFlipped.contains(c->op)) {
        return std::nullopt;
    }
    const QString flipped = kFlipped.value(c->op);
    const QString text = textOf(in.text, c->right) + u' ' + flipped + u' ' + textOf(in.text, c->left);
    return offer("PyFlipComparison", tr("Flip '%1' to '%2'").arg(c->op, flipped),
                 {{startOf(c->node), endOf(c->node), text}});
}

Offer negateComparison(const Input& in) {
    static const QHash<QString, QString> kNegated = {
        {"==", "!="}, {"!=", "=="}, {"<", ">="}, {">=", "<"}, {">", "<="}, {"<=", ">"},
        {"is", "is not"}, {"is not", "is"}, {"in", "not in"}, {"not in", "in"}};
    const std::optional<Comparison> c = comparisonAt(in);
    if (!c || !kNegated.contains(c->op)) {
        return std::nullopt;
    }
    const QString negatedOp = kNegated.value(c->op);
    const QString comparison = textOf(in.text, c->left) + u' ' + negatedOp + u' ' + textOf(in.text, c->right);
    // 外面已經有 not 時把它拿掉，否則加上 not / Drop an enclosing not, or add one.
    TSNode outer = ts_node_parent(c->node);
    if (is(outer, "parenthesized_expression")) {
        outer = ts_node_parent(outer);
    }
    const bool hasNot = is(outer, "not_operator");
    const TSNode target = hasNot ? outer : c->node;
    return offer("PyNegateComparison", tr("Negate '%1' to '%2'").arg(c->op, negatedOp),
                 {{startOf(target), endOf(target), hasNot ? comparison : QStringLiteral("not ") + comparison}});
}

// 同一個運算子串起來的運算元 / The operands chained by one operator.
void flatten(const QString& text, TSNode node, const QString& op, QList<TSNode>& operands) {
    if (is(node, "boolean_operator") && textOf(text, field(node, "operator")) == op) {
        flatten(text, field(node, "left"), op, operands);
        flatten(text, field(node, "right"), op, operands);
        return;
    }
    operands.append(node);
}

Offer deMorgan(const Input& in) {
    TSNode node = ancestor(in.node, {"boolean_operator"});
    if (isNull(node)) {
        return std::nullopt;
    }
    const QString op = textOf(in.text, field(node, "operator"));
    // 往上找到同一個運算子串的最外層 / Climb to the outermost node of the same chain.
    while (is(ts_node_parent(node), "boolean_operator") && textOf(in.text, field(ts_node_parent(node), "operator")) == op) {
        node = ts_node_parent(node);
    }
    QList<TSNode> operands;
    flatten(in.text, node, op, operands);
    QStringList parts;
    for (const TSNode operand : operands) {
        parts.append(negated(in.text, operand));
    }
    const QString other = op == QStringLiteral("and") ? QStringLiteral(" or ") : QStringLiteral(" and ");
    const QString inner = parts.join(other);
    TSNode outer = ts_node_parent(node);
    if (is(outer, "parenthesized_expression")) {
        outer = ts_node_parent(outer);
    }
    const bool hasNot = is(outer, "not_operator");
    const TSNode target = hasNot ? outer : node;
    const QString replacement = hasNot ? inner : QStringLiteral("not (") + inner + u')';
    return offer("PyDemorgan", tr("Apply De Morgan's law"), {{startOf(target), endOf(target), replacement}});
}

// 游標在 if 這一行（關鍵字或條件）時的 if 敘述 / The if statement whose header line holds the caret.
TSNode ifHeaderAt(const Input& in) {
    const TSNode node = ancestor(in.node, {"if_statement"});
    if (isNull(node) || in.position > startOf(field(node, "consequence"))) {
        return TSNode{};
    }
    return node;
}

QList<TSNode> alternatives(TSNode ifNode) {
    QList<TSNode> result;
    for (const TSNode child : namedChildren(ifNode)) {
        if (is(child, "else_clause") || is(child, "elif_clause")) {
            result.append(child);
        }
    }
    return result;
}

Offer invertIf(const Input& in) {
    const TSNode node = ifHeaderAt(in);
    if (isNull(node)) {
        return std::nullopt;
    }
    const QList<TSNode> others = alternatives(node);
    if (others.size() != 1 || !is(others.first(), "else_clause")) {
        return std::nullopt;
    }
    const QString indent = indentAt(in.text, startOf(node));
    const QString text = QStringLiteral("if ") + negated(in.text, field(node, "condition")) + QStringLiteral(":\n")
                         + linesOf(in.text, field(others.first(), "body")) + u'\n' + indent + QStringLiteral("else:\n")
                         + linesOf(in.text, field(node, "consequence"));
    return offer("PyInvertIfCondition", tr("Invert 'if' condition"), {{startOf(node), endOf(node), text}});
}

Offer splitIf(const Input& in) {
    const TSNode node = ifHeaderAt(in);
    const TSNode condition = isNull(node) ? TSNode{} : field(node, "condition");
    if (isNull(node) || !alternatives(node).isEmpty() || !is(condition, "boolean_operator")
        || textOf(in.text, field(condition, "operator")) != QStringLiteral("and")) {
        return std::nullopt;
    }
    const QString indent = indentAt(in.text, startOf(node));
    const QString inner = indentStep(indent);
    const QString body = reindent(linesOf(in.text, field(node, "consequence")), inner, indentStep(inner));
    const QString text = QStringLiteral("if ") + textOf(in.text, field(condition, "left")) + QStringLiteral(":\n") + inner
                         + QStringLiteral("if ") + textOf(in.text, field(condition, "right")) + QStringLiteral(":\n") + body;
    return offer("PySplitIf", tr("Split into 2 'if's"), {{startOf(node), endOf(node), text}});
}

Offer joinIf(const Input& in) {
    const TSNode node = ifHeaderAt(in);
    if (isNull(node) || !alternatives(node).isEmpty()) {
        return std::nullopt;
    }
    const TSNode block = field(node, "consequence");
    const TSNode inner = ts_node_named_child_count(block) == 1 ? ts_node_named_child(block, 0) : TSNode{};
    if (!is(inner, "if_statement") || !alternatives(inner).isEmpty()) {
        return std::nullopt;
    }
    const QString indent = indentAt(in.text, startOf(node));
    const QString body = reindent(linesOf(in.text, field(inner, "consequence")), indentStep(indentStep(indent)),
                                  indentStep(indent));
    const QString text = QStringLiteral("if ") + parenthesized(in.text, field(node, "condition")) + QStringLiteral(" and ")
                         + parenthesized(in.text, field(inner, "condition")) + QStringLiteral(":\n") + body;
    return offer("PyJoinIf", tr("Merge nested 'if's"), {{startOf(node), endOf(node), text}});
}

Offer transformConditional(const Input& in) {
    const TSNode expression = ancestor(in.node, {"conditional_expression"});
    if (isNull(expression) || ts_node_named_child_count(expression) != 3) {
        return std::nullopt;
    }
    const TSNode parent = ts_node_parent(expression);
    QString prefix;
    TSNode statement{};
    if (is(parent, "assignment") && is(ts_node_parent(parent), "expression_statement")
        && startOf(field(parent, "right")) == startOf(expression)) {
        prefix = in.text.mid(startOf(parent), startOf(expression) - startOf(parent));
        statement = ts_node_parent(parent);
    } else if (is(parent, "return_statement")) {
        prefix = QStringLiteral("return ");
        statement = parent;
    } else {
        return std::nullopt;
    }
    const QString indent = indentAt(in.text, startOf(statement));
    const QString inner = indentStep(indent);
    const QString text = QStringLiteral("if ") + textOf(in.text, ts_node_named_child(expression, 1)) + QStringLiteral(":\n")
                         + inner + prefix + textOf(in.text, ts_node_named_child(expression, 0)) + u'\n' + indent
                         + QStringLiteral("else:\n") + inner + prefix + textOf(in.text, ts_node_named_child(expression, 2));
    return offer("PyTransformConditionalExpression", tr("Transform conditional expression into 'if' statement"),
                 {{startOf(statement), endOf(statement), text}});
}

Offer yieldFrom(const Input& in) {
    const TSNode loop = ancestor(in.node, {"for_statement"});
    if (isNull(loop) || !isNull(field(loop, "alternative")) || in.position > startOf(field(loop, "body"))) {
        return std::nullopt;
    }
    const TSNode body = field(loop, "body");
    const TSNode statement = ts_node_named_child_count(body) == 1 ? ts_node_named_child(body, 0) : TSNode{};
    const TSNode yielded = is(statement, "expression_statement") ? ts_node_named_child(statement, 0) : TSNode{};
    if (!is(yielded, "yield") || ts_node_named_child_count(yielded) != 1
        || textOf(in.text, ts_node_named_child(yielded, 0)) != textOf(in.text, field(loop, "left"))) {
        return std::nullopt;
    }
    return offer("PyYieldFrom", tr("Transform explicit iteration with 'yield' into 'yield from' expression"),
                 {{startOf(loop), endOf(loop), QStringLiteral("yield from ") + textOf(in.text, field(loop, "right"))}});
}

Offer comprehensionToLoop(const Input& in) {
    const TSNode comprehension = ancestor(in.node, {"list_comprehension"});
    const TSNode assignment = isNull(comprehension) ? TSNode{} : ts_node_parent(comprehension);
    if (!is(assignment, "assignment") || !is(ts_node_parent(assignment), "expression_statement")
        || startOf(field(assignment, "right")) != startOf(comprehension)) {
        return std::nullopt;
    }
    const QString target = textOf(in.text, field(assignment, "left"));
    const TSNode statement = ts_node_parent(assignment);
    QString indent = indentAt(in.text, startOf(statement));
    QString text = target + QStringLiteral(" = []");
    for (const TSNode clause : namedChildren(comprehension)) {
        if (is(clause, "for_in_clause")) {
            text += u'\n' + indent + QStringLiteral("for ") + textOf(in.text, field(clause, "left")) + QStringLiteral(" in ")
                    + textOf(in.text, field(clause, "right")) + u':';
        } else if (is(clause, "if_clause")) {
            text += u'\n' + indent + QStringLiteral("if ") + textOf(in.text, ts_node_named_child(clause, 0)) + u':';
        } else {
            continue;
        }
        indent = indentStep(indent);
    }
    text += u'\n' + indent + target + QStringLiteral(".append(") + textOf(in.text, field(comprehension, "body")) + u')';
    return offer("PyReplaceListComprehensionWithFor", tr("Replace list comprehension with for loop"),
                 {{startOf(statement), endOf(statement), text}});
}

}  // namespace

QList<Offer> logicIntentions(const Input& in) {
    return {flipComparison(in), negateComparison(in), deMorgan(in),   invertIf(in),           splitIf(in),
            joinIf(in),         transformConditional(in), yieldFrom(in), comprehensionToLoop(in)};
}

}  // namespace je::py
