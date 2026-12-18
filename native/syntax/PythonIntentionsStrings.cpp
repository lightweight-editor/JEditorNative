// 字串的意圖動作：引號、三引號、f-string、str.format、t-string、複製內容。
// String intentions: quotes, triple quotes, f-strings, str.format, t-strings and copying the value.

#include "syntax/PythonNodes.h"

#include <QCoreApplication>
#include <QHash>
#include <QRegularExpression>

namespace je::py {

namespace {

constexpr int kTripleQuote = 3;

QString tr(const char* text) {
    return QCoreApplication::translate("PythonIntentions", text);
}

// 一個字串常值拆成前綴、引號與內容 / A string literal split into prefix, quote and body.
struct StringLiteral {
    TSNode node{};
    QString prefix;
    QString quote;
    QString body;
    bool hasInterpolation = false;
};

std::optional<StringLiteral> literalOf(const QString& text, TSNode node) {
    if (!is(node, "string")) {
        return std::nullopt;
    }
    StringLiteral literal{node, {}, {}, {}, false};
    const QString source = textOf(text, node);
    qsizetype quoteAt = 0;
    while (quoteAt < source.size() && source[quoteAt] != u'"' && source[quoteAt] != u'\'') {
        ++quoteAt;
    }
    // 沒有引號（語法錯誤留下的空節點）時不算字串常值，呼叫端會讀 quote 的第一個字
    // Without a quote (an empty node left by a syntax error) it is no literal: callers read quote's first character.
    if (quoteAt >= source.size()) {
        return std::nullopt;
    }
    const QChar quoteChar = source[quoteAt];
    const bool triple = source.mid(quoteAt, kTripleQuote) == QString(kTripleQuote, quoteChar);
    literal.prefix = source.left(quoteAt);
    literal.quote = source.mid(quoteAt, triple ? kTripleQuote : 1);
    const qsizetype bodyStart = quoteAt + literal.quote.size();
    literal.body = source.mid(bodyStart, source.size() - bodyStart - literal.quote.size());
    for (const TSNode child : namedChildren(node)) {
        literal.hasInterpolation = literal.hasInterpolation || is(child, "interpolation");
    }
    return literal;
}

std::optional<StringLiteral> literalAt(const Input& in) {
    return literalOf(in.text, ancestor(in.node, {"string"}));
}

bool hasPrefix(const StringLiteral& literal, QChar letter) {
    return literal.prefix.contains(letter, Qt::CaseInsensitive);
}

// 把內容從一種引號改寫成另一種：舊引號不必再跳脫，新引號要跳脫
// Rewrite a body from one quote to the other: the old quote no longer needs escaping, the new one does.
QString requote(const QString& body, QChar from, QChar to) {
    QString result;
    for (qsizetype i = 0; i < body.size(); ++i) {
        const QChar ch = body[i];
        if (ch == u'\\' && i + 1 < body.size()) {
            const QChar next = body[++i];
            result += next == from ? QString(next) : QString(ch) + next;
        } else if (ch == to) {
            result += u'\\' + QString(ch);
        } else {
            result += ch;
        }
    }
    return result;
}

Offer switchQuotes(const Input& in) {
    const std::optional<StringLiteral> literal = literalAt(in);
    if (!literal || literal->quote.size() != 1 || hasPrefix(*literal, u'r') || literal->hasInterpolation) {
        return std::nullopt;
    }
    const QChar from = literal->quote[0];
    const QChar to = from == u'"' ? u'\'' : u'"';
    const QString title = from == u'\'' ? tr("Convert single-quoted string to double-quoted string")
                                        : tr("Convert double-quoted string to single-quoted string");
    const QString text = literal->prefix + to + requote(literal->body, from, to) + to;
    return offer("PyQuotedString", title, {{startOf(literal->node), endOf(literal->node), text}});
}

Offer tripleToSingle(const Input& in) {
    const std::optional<StringLiteral> literal = literalAt(in);
    if (!literal || literal->quote.size() != kTripleQuote || hasPrefix(*literal, u'r')) {
        return std::nullopt;
    }
    const QChar quote = literal->quote[0];
    QString body = requote(literal->body, QChar(), quote);
    body.replace(u'\n', QStringLiteral("\\n"));
    return offer("PyConvertTripleQuotedString", tr("Convert triple-quoted string to single-quoted string"),
                 {{startOf(literal->node), endOf(literal->node), literal->prefix + quote + body + quote}});
}

QString decodeEscapes(const QString& body) {
    QString value;
    for (qsizetype i = 0; i < body.size(); ++i) {
        if (body[i] != u'\\' || i + 1 >= body.size()) {
            value += body[i];
            continue;
        }
        const QChar next = body[++i];
        value += next == u'n' ? QChar(u'\n') : next == u't' ? QChar(u'\t') : next == u'r' ? QChar(u'\r') : next;
    }
    return value;
}

Offer copyLiteral(const Input& in) {
    const std::optional<StringLiteral> literal = literalAt(in);
    if (!literal || literal->hasInterpolation) {
        return std::nullopt;
    }
    IntentionOffer result = offer("PyCopyStringLiteralToClipboard", tr("Copy string literal to clipboard"), {});
    result.clipboard = hasPrefix(*literal, u'r') ? literal->body : decodeEscapes(literal->body);
    return result;
}

Offer fStringToTString(const Input& in) {
    const std::optional<StringLiteral> literal = literalAt(in);
    if (!literal || !hasPrefix(*literal, u'f')) {
        return std::nullopt;
    }
    QString prefix = literal->prefix;
    prefix.replace(u'f', u't').replace(u'F', u'T');
    const int start = startOf(literal->node);
    return offer("PyFStringToTString", tr("Convert f-string to t-string"),
                 {{start, start + static_cast<int>(literal->prefix.size()), prefix}});
}

QString escapeBraces(QString body) {
    return body.replace(u'{', QStringLiteral("{{")).replace(u'}', QStringLiteral("}}"));
}

// % 格式的一個欄位改寫成 str.format 的寫法 / One % field rewritten in str.format syntax.
QString formatField(const QRegularExpressionMatch& match) {
    const QString type = match.captured(5);
    if (type == u"s") {
        return {};
    }
    if (type == u"r" || type == u"a") {
        return u'!' + type;
    }
    const QString kind = type == u"i" || type == u"u" ? QStringLiteral("d") : type;
    return u':' + match.captured(2) + match.captured(3) + match.captured(4) + kind;
}

// "% 格式" 的參數：tuple 的每一項，或單一運算式 / The % arguments: each tuple item, or the single expression.
QStringList percentArguments(const QString& text, TSNode right) {
    QStringList arguments;
    if (is(right, "tuple")) {
        for (const TSNode item : namedChildren(right)) {
            arguments.append(textOf(text, item));
        }
    } else {
        arguments.append(textOf(text, right));
    }
    return arguments;
}

// 把 % 格式轉成 {} 欄位；fieldText 決定 {} 裡放什麼（空白或參數本身）
// Turn % fields into {} fields; fieldText decides what goes inside the braces (nothing, or the argument).
std::optional<QString> convertPercent(const QString& body, const QStringList& arguments, bool inline_) {
    static const QRegularExpression field(
        QStringLiteral(R"re(%(\([^)]*\))?([-#0 +]*)(\d+)?(\.\d+)?[hlL]?([diouxXeEfFgGcrsa%]))re"));
    QString result;
    qsizetype last = 0;
    int next = 0;
    for (QRegularExpressionMatchIterator it = field.globalMatch(body); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        result += escapeBraces(body.mid(last, match.capturedStart() - last));
        last = match.capturedEnd();
        if (match.captured(5) == u"%") {
            result += u'%';
            continue;
        }
        if (!match.captured(1).isEmpty() || next >= arguments.size()) {
            return std::nullopt;
        }
        result += u'{' + (inline_ ? arguments[next] : QString()) + formatField(match) + u'}';
        ++next;
    }
    if (next != arguments.size()) {
        return std::nullopt;
    }
    return result + escapeBraces(body.mid(last));
}

bool fitsInFString(const QStringList& expressions, QChar quote) {
    for (const QString& expression : expressions) {
        if (expression.contains(quote) || expression.contains(u'\\') || expression.contains(u'\n')) {
            return false;
        }
    }
    return true;
}

QList<Offer> percentFormat(const Input& in) {
    const TSNode node = ancestor(in.node, {"binary_operator"});
    const std::optional<StringLiteral> literal = isNull(node) ? std::nullopt : literalOf(in.text, field(node, "left"));
    if (!literal || textOf(in.text, field(node, "operator")) != u"%" || literal->hasInterpolation
        || hasPrefix(*literal, u'b') || hasPrefix(*literal, u'f')) {
        return {};
    }
    const QStringList arguments = percentArguments(in.text, field(node, "right"));
    QList<Offer> offers;
    if (const std::optional<QString> body = convertPercent(literal->body, arguments, false)) {
        const QString text = literal->prefix + literal->quote + *body + literal->quote + QStringLiteral(".format(")
                             + arguments.join(QStringLiteral(", ")) + u')';
        offers.append(offer("PyConvertFormatOperatorToMethod", tr("Replace with str.format() call"),
                            {{startOf(node), endOf(node), text}}));
    }
    const std::optional<QString> inlined = convertPercent(literal->body, arguments, true);
    if (inlined && fitsInFString(arguments, literal->quote[0])) {
        const QString text = u'f' + literal->prefix + literal->quote + *inlined + literal->quote;
        offers.append(offer("PyConvertToFString", tr("Convert to f-string"), {{startOf(node), endOf(node), text}}));
    }
    return offers;
}

// str.format 的引數：位置與關鍵字 / The arguments of str.format, positional and keyword.
struct FormatArguments {
    QStringList positional;
    QHash<QString, QString> keyword;
};

std::optional<FormatArguments> formatArguments(const QString& text, TSNode list) {
    FormatArguments result;
    for (const TSNode argument : namedChildren(list)) {
        if (is(argument, "keyword_argument")) {
            result.keyword.insert(textOf(text, field(argument, "name")), textOf(text, field(argument, "value")));
        } else if (is(argument, "list_splat") || is(argument, "dictionary_splat")) {
            return std::nullopt;
        } else {
            result.positional.append(textOf(text, argument));
        }
    }
    return result;
}

// 把 {欄位} 換成引數的運算式；{} 依序編號 / Replace {field} with the argument's expression; {} numbers in order.
std::optional<QString> inlineFormatFields(const QString& body, const FormatArguments& arguments, QStringList* used) {
    static const QRegularExpression fieldPattern(QStringLiteral(R"re(\{\{|\}\}|\{([^{}!:.\[]*)([^{}!:]*)((?:![rsa])?(?::[^{}]*)?)\})re"));
    QString result;
    qsizetype last = 0;
    int automatic = 0;
    for (QRegularExpressionMatchIterator it = fieldPattern.globalMatch(body); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        result += body.mid(last, match.capturedStart() - last);
        last = match.capturedEnd();
        if (match.captured(0) == u"{{" || match.captured(0) == u"}}") {
            result += match.captured(0);
            continue;
        }
        const QString name = match.captured(1);
        bool numeric = false;
        const int index = name.isEmpty() ? automatic++ : name.toInt(&numeric);
        const QString expression = name.isEmpty() || numeric ? arguments.positional.value(index) : arguments.keyword.value(name);
        if (expression.isEmpty()) {
            return std::nullopt;
        }
        used->append(expression);
        result += u'{' + expression + match.captured(2) + match.captured(3) + u'}';
    }
    return result + body.mid(last);
}

Offer formatToFString(const Input& in) {
    const TSNode call = ancestor(in.node, {"call"});
    const TSNode function = isNull(call) ? TSNode{} : field(call, "function");
    const std::optional<StringLiteral> literal = is(function, "attribute") ? literalOf(in.text, field(function, "object"))
                                                                           : std::nullopt;
    if (!literal || textOf(in.text, field(function, "attribute")) != u"format" || literal->hasInterpolation
        || hasPrefix(*literal, u'b')) {
        return std::nullopt;
    }
    const std::optional<FormatArguments> arguments = formatArguments(in.text, field(call, "arguments"));
    QStringList used;
    const std::optional<QString> body = arguments ? inlineFormatFields(literal->body, *arguments, &used) : std::nullopt;
    if (!body || !fitsInFString(used, literal->quote[0])) {
        return std::nullopt;
    }
    return offer("PyConvertToFString", tr("Convert to f-string"),
                 {{startOf(call), endOf(call), u'f' + literal->prefix + literal->quote + *body + literal->quote}});
}

void flattenPlus(const QString& text, TSNode node, QList<TSNode>& parts) {
    if (is(node, "binary_operator") && textOf(text, field(node, "operator")) == u"+") {
        flattenPlus(text, field(node, "left"), parts);
        flattenPlus(text, field(node, "right"), parts);
        return;
    }
    parts.append(node);
}

// str(x) 在 f-string 裡就是 x / str(x) is just x inside an f-string.
QString unwrapStr(const QString& text, TSNode node) {
    const TSNode arguments = field(node, "arguments");
    if (is(node, "call") && textOf(text, field(node, "function")) == u"str" && ts_node_named_child_count(arguments) == 1) {
        return textOf(text, ts_node_named_child(arguments, 0));
    }
    return textOf(text, node);
}

Offer concatenationToFString(const Input& in) {
    TSNode node = ancestor(in.node, {"binary_operator"});
    while (!isNull(node) && is(ts_node_parent(node), "binary_operator") && textOf(in.text, field(ts_node_parent(node), "operator")) == u"+") {
        node = ts_node_parent(node);
    }
    if (isNull(node) || textOf(in.text, field(node, "operator")) != u"+") {
        return std::nullopt;
    }
    QList<TSNode> parts;
    flattenPlus(in.text, node, parts);
    QString body;
    QStringList expressions;
    bool anyString = false;
    for (const TSNode part : parts) {
        const std::optional<StringLiteral> literal = literalOf(in.text, part);
        if (literal && (literal->quote.size() != 1 || literal->hasInterpolation || hasPrefix(*literal, u'b')
                        || hasPrefix(*literal, u'r'))) {
            return std::nullopt;
        }
        if (literal) {
            anyString = true;
            body += escapeBraces(requote(literal->body, literal->quote[0], u'"'));
        } else {
            expressions.append(unwrapStr(in.text, part));
            body += u'{' + expressions.last() + u'}';
        }
    }
    if (!anyString || expressions.isEmpty() || !fitsInFString(expressions, u'"')) {
        return std::nullopt;
    }
    return offer("PyStringConcatenationToFormat", tr("Replace '+' with f-string"),
                 {{startOf(node), endOf(node), QStringLiteral("f\"") + body + u'"'}});
}

}  // namespace

QList<Offer> stringIntentions(const Input& in) {
    QList<Offer> offers = {switchQuotes(in),    tripleToSingle(in), copyLiteral(in), fStringToTString(in),
                           formatToFString(in), concatenationToFString(in)};
    offers.append(percentFormat(in));
    return offers;
}

}  // namespace je::py
