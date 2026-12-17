#include "syntax/PythonEditing.h"

#include "syntax/PythonNodes.h"

#include <QCoreApplication>
#include <QHash>
#include <QRegularExpression>

#include <algorithm>
#include <tuple>

namespace je {

namespace {

using py::indentAt;
using py::lineEnd;
using py::lineStart;

QString tr(const char* text) {
    return QCoreApplication::translate("PythonEditing", text);
}

QString step(const QString& indent) {
    return indent + QString(py::kIndentWidth, u' ');
}

// 一組完整的行與它們最小的縮排 / A run of whole lines and their smallest indentation.
struct LineBlock {
    int start = 0;
    int end = 0;
    QString lines;
    QString indent;
};

LineBlock wholeLines(const QString& text, int selectionStart, int selectionEnd) {
    LineBlock block;
    block.start = lineStart(text, selectionStart);
    const int lastChar = selectionEnd > selectionStart && lineStart(text, selectionEnd) == selectionEnd ? selectionEnd - 1
                                                                                                       : selectionEnd;
    block.end = lineEnd(text, std::max(lastChar, block.start));
    block.lines = text.mid(block.start, block.end - block.start);
    qsizetype smallest = -1;
    for (const QString& line : block.lines.split(u'\n')) {
        if (!line.trimmed().isEmpty()) {
            const qsizetype indent = line.size() - QString(line).remove(QRegularExpression(QStringLiteral("^[ \\t]+"))).size();
            smallest = smallest < 0 ? indent : std::min(smallest, indent);
        }
    }
    block.indent = QString(std::max<qsizetype>(0, smallest), u' ');
    return block;
}

IntentionOffer statementSurround(const LineBlock& block, const char* id, const QString& title, const QString& header,
                                 const QString& footer) {
    const QString body = py::reindent(block.lines, block.indent, step(block.indent));
    const QString text = block.indent + header + u'\n' + body + footer;
    const qsizetype caretInHeader = header.indexOf(u'|');
    QString cleaned = text;
    cleaned.remove(block.indent.size() + caretInHeader, 1);
    const int caret = block.start + static_cast<int>(block.indent.size() + caretInHeader);
    return py::offer(id, title, {{block.start, block.end, cleaned}}, caret);
}

}  // namespace

QList<IntentionOffer> pythonSurroundOptions(const QString& text, int selectionStart, int selectionEnd) {
    QList<IntentionOffer> options;
    const bool inLine = selectionEnd > selectionStart && lineStart(text, selectionStart) == lineStart(text, selectionEnd)
                        && text.mid(selectionStart, selectionEnd - selectionStart).trimmed()
                               != text.mid(lineStart(text, selectionStart), lineEnd(text, selectionStart) - lineStart(text, selectionStart)).trimmed();
    if (inLine) {
        const QString expression = text.mid(selectionStart, selectionEnd - selectionStart);
        for (const auto& [id, title, wrapped] : {std::tuple{"SurroundParens", tr("(expr)"), u'(' + expression + u')'},
                                                 std::tuple{"SurroundNot", tr("not (expr)"), QStringLiteral("not (") + expression + u')'},
                                                 std::tuple{"SurroundStr", tr("str(expr)"), QStringLiteral("str(") + expression + u')'}}) {
            options.append(py::offer(id, title, {{selectionStart, selectionEnd, wrapped}}));
        }
        return options;
    }
    const LineBlock block = wholeLines(text, selectionStart, selectionEnd);
    const QString else_ = u'\n' + block.indent + QStringLiteral("else:\n") + step(block.indent) + QStringLiteral("pass");
    const QString except = u'\n' + block.indent + QStringLiteral("except Exception:\n") + step(block.indent) + QStringLiteral("pass");
    const QString finally_ = u'\n' + block.indent + QStringLiteral("finally:\n") + step(block.indent) + QStringLiteral("pass");
    options << statementSurround(block, "SurroundIf", tr("if"), QStringLiteral("if |:"), QString())
            << statementSurround(block, "SurroundIfElse", tr("if / else"), QStringLiteral("if |:"), else_)
            << statementSurround(block, "SurroundWhile", tr("while"), QStringLiteral("while |:"), QString())
            << statementSurround(block, "SurroundFor", tr("for"), QStringLiteral("for | in :"), QString())
            << statementSurround(block, "SurroundTryExcept", tr("try / except"), QStringLiteral("try:|"), except)
            << statementSurround(block, "SurroundTryFinally", tr("try / finally"), QStringLiteral("try:|"), finally_)
            << statementSurround(block, "SurroundWith", tr("with"), QStringLiteral("with |:"), QString());
    return options;
}

namespace {

// 把一個複合敘述換成某個區塊的內容（往外縮一層）/ Replace a compound statement by one of its blocks, dedented.
IntentionOffer unwrapTo(const QString& text, TSNode statement, TSNode block, const char* id, const QString& title) {
    const QString indent = indentAt(text, py::startOf(statement));
    const int start = lineStart(text, py::startOf(statement));
    const QString body = py::reindent(py::linesOf(text, block), step(indent), indent);
    return py::offer(id, title, {{start, py::endOf(statement), body}}, start + static_cast<int>(indent.size()));
}

IntentionOffer removeClause(const QString& text, TSNode clause, const char* id, const QString& title) {
    const int start = lineStart(text, py::startOf(clause));
    const int from = start > 0 ? start - 1 : start;
    return py::offer(id, title, {{from, py::endOf(clause), QString()}});
}

void addIfOptions(const QString& text, TSNode statement, int position, QList<IntentionOffer>& options) {
    TSNode elseClause{};
    for (const TSNode child : py::namedChildren(statement)) {
        if (py::is(child, "elif_clause")) {
            return;
        }
        elseClause = py::is(child, "else_clause") ? child : elseClause;
    }
    const bool inElse = !py::isNull(elseClause) && position >= py::startOf(elseClause);
    if (!inElse) {
        options.append(unwrapTo(text, statement, py::field(statement, "consequence"), "UnwrapIf", tr("Unwrap 'if...'")));
    }
    if (!py::isNull(elseClause)) {
        options.append(unwrapTo(text, statement, py::field(elseClause, "body"), "UnwrapElse", tr("Unwrap 'else...'")));
        options.append(removeClause(text, elseClause, "RemoveElse", tr("Remove 'else...'")));
    }
}

}  // namespace

QList<IntentionOffer> pythonUnwrapOptions(const TSTree* tree, const QString& text, int position) {
    QList<IntentionOffer> options;
    if (tree == nullptr) {
        return options;
    }
    const TSNode node = py::nodeAt(tree, position);
    const TSNode parens = py::ancestor(node, {"parenthesized_expression"});
    if (!py::isNull(parens) && ts_node_named_child_count(parens) == 1) {
        options.append(py::offer("UnwrapParens", tr("Unwrap parentheses"),
                                 {{py::startOf(parens), py::endOf(parens), py::textOf(text, ts_node_named_child(parens, 0))}}));
    }
    const TSNode statement = py::ancestor(node, {"if_statement", "for_statement", "while_statement", "with_statement", "try_statement"});
    if (py::isNull(statement)) {
        return options;
    }
    if (py::is(statement, "if_statement")) {
        addIfOptions(text, statement, position, options);
        return options;
    }
    const QString keyword = QString::fromLatin1(ts_node_type(statement)).section(u'_', 0, 0);
    options.append(unwrapTo(text, statement, py::field(statement, "body"), "UnwrapStatement",
                            tr("Unwrap '%1...'").arg(keyword)));
    return options;
}

namespace {

QString closingBrackets(const QString& line) {
    QString stack;
    QChar quote;
    for (const QChar ch : line) {
        if (!quote.isNull()) {
            quote = ch == quote ? QChar() : quote;
        } else if (ch == u'"' || ch == u'\'') {
            quote = ch;
        } else if (ch == u'#') {
            break;
        } else if (ch == u'(' || ch == u'[' || ch == u'{') {
            stack.append(ch == u'(' ? u')' : ch == u'[' ? u']' : u'}');
        } else if ((ch == u')' || ch == u']' || ch == u'}') && !stack.isEmpty() && stack.back() == ch) {
            stack.chop(1);
        }
    }
    std::reverse(stack.begin(), stack.end());
    return stack;
}

}  // namespace

IntentionOffer pythonCompleteStatement(const QString& text, int position) {
    static const QRegularExpression compound(
        QStringLiteral(R"re(^\s*(async\s+)?(def|class|if|elif|else|for|while|with|try|except|finally|match|case)\b)re"));
    const int start = lineStart(text, position);
    const int end = lineEnd(text, position);
    const QString line = text.mid(start, end - start);
    const QString indent = indentAt(text, position);
    QString addition = closingBrackets(line);
    const QString trimmed = (line + addition).trimmed();
    QString nextIndent = indent;
    if (compound.match(line).hasMatch()) {
        if (trimmed.startsWith(QStringLiteral("def ")) && !trimmed.contains(u'(')) {
            addition += QStringLiteral("()");
        }
        if (!trimmed.endsWith(u':')) {
            addition += u':';
        }
        nextIndent = step(indent);
    }
    const QString inserted = addition + u'\n' + nextIndent;
    return py::offer("CompleteStatement", tr("Complete Current Statement"), {{end, end, inserted}},
                     end + static_cast<int>(inserted.size()));
}

std::optional<PostfixExpansion> pythonPostfixAt(const QString& text, int position) {
    static const QHash<QString, QString> kTemplates = {
        {"if", "if $EXPR:\n    $0"},
        {"ifn", "if $EXPR is None:\n    $0"},
        {"ifnn", "if $EXPR is not None:\n    $0"},
        {"not", "not $EXPR$0"},
        {"par", "($EXPR)$0"},
        {"for", "for ${1:item} in $EXPR:\n    $0"},
        {"while", "while $EXPR:\n    $0"},
        {"return", "return $EXPR$0"},
        {"print", "print($EXPR)$0"},
        {"len", "len($EXPR)$0"},
        {"main", "if __name__ == '__main__':\n    $EXPR$0"},
        {"isinstance", "isinstance($EXPR, ${1:type})$0"},
    };
    const int start = lineStart(text, position);
    const QString before = text.mid(start, position - start);
    const qsizetype dot = before.lastIndexOf(u'.');
    const QString key = dot < 0 ? QString() : before.mid(dot + 1);
    if (!kTemplates.contains(key)) {
        return std::nullopt;
    }
    // 往回吃掉一個運算式：識別字、點、成對的括號與字串 / Walk back over one expression: names, dots, brackets, strings.
    qsizetype from = dot;
    int depth = 0;
    while (from > 0) {
        const QChar ch = before[from - 1];
        if (ch == u')' || ch == u']' || ch == u'}') {
            ++depth;
        } else if ((ch == u'(' || ch == u'[' || ch == u'{') && depth > 0) {
            --depth;
        } else if (depth == 0 && !(ch.isLetterOrNumber() || ch == u'_' || ch == u'.' || ch == u'"' || ch == u'\'')) {
            break;
        }
        --from;
    }
    const QString expression = before.mid(from, dot - from);
    if (expression.isEmpty() || depth != 0) {
        return std::nullopt;
    }
    QString escaped = expression;
    escaped.replace(u'$', QStringLiteral("\\$"));
    QString body = kTemplates.value(key);
    body.replace(QStringLiteral("$EXPR"), escaped);
    return PostfixExpansion{start + static_cast<int>(from), body};
}

QString pythonMethodFirstParameter(const QString& text, int position) {
    static const QRegularExpression def(QStringLiteral(R"re(^(\s*)(async\s+)?def\s+\w+\($)re"));
    const int start = lineStart(text, position);
    const QRegularExpressionMatch match = def.match(text.mid(start, position - start));
    if (!match.hasMatch() || match.captured(1).isEmpty()) {
        return {};
    }
    const qsizetype indent = match.captured(1).size();
    QString decorators;
    // 往上找：同縮排的裝飾器，第一個縮排較小的非空行要是 class / Walk up: decorators at the same indent, then a class.
    for (int line = start; line > 0;) {
        const int previous = lineStart(text, line - 1);
        const QString content = text.mid(previous, line - 1 - previous);
        line = previous;
        const QString trimmed = content.trimmed();
        const qsizetype contentIndent = content.size() - QString(content).remove(QRegularExpression(QStringLiteral("^\\s+"))).size();
        if (trimmed.isEmpty()) {
            continue;
        }
        if (contentIndent == indent && trimmed.startsWith(u'@')) {
            decorators += trimmed;
            continue;
        }
        if (contentIndent >= indent) {
            continue;
        }
        if (!trimmed.startsWith(QStringLiteral("class "))) {
            return {};
        }
        break;
    }
    if (decorators.contains(QStringLiteral("@staticmethod"))) {
        return {};
    }
    return decorators.contains(QStringLiteral("@classmethod")) ? QStringLiteral("cls") : QStringLiteral("self");
}

}  // namespace je
