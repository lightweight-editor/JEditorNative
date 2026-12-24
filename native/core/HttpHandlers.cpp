#include "core/HttpHandlers.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <optional>
#include <utility>

namespace je {

namespace {

constexpr int kMaxStatementChars = 80;

QString tr(const char* text) {
    return QCoreApplication::translate("HttpHandlers", text);
}

struct Token {
    enum class Kind { Name, String, Number, Symbol, End };
    Kind kind = Kind::End;
    QString text;
    qsizetype start = 0;
    bool newLine = false;
    /// 含有 ${…} 的範本字串，不能當成值 / A template string with ${…}, which is no plain value.
    bool dynamic = false;
};

bool isNameStart(QChar c) {
    return c.isLetter() || c == u'_' || c == u'$';
}

/// 只切出會用到的記號；其他字元各自成為一個符號，由剖析器拒絕。
/// Splits out only the tokens in use. Any other character becomes a symbol of its own, which the parser rejects.
class Lexer {
public:
    explicit Lexer(const QString& text) : text_(text) {}

    QList<Token> run() {
        QList<Token> tokens;
        do {
            tokens.append(next());
        } while (tokens.last().kind != Token::Kind::End);
        return tokens;
    }

private:
    QChar at(qsizetype index) const { return index < text_.size() ? text_.at(index) : QChar(); }

    void skipSpace(Token& token) {
        while (at_ < text_.size()) {
            const QChar c = at(at_);
            if (c.isSpace()) {
                token.newLine = token.newLine || c == u'\n';
                ++at_;
            } else if (c == u'/' && at(at_ + 1) == u'/') {
                const qsizetype end = text_.indexOf(u'\n', at_);
                at_ = end < 0 ? text_.size() : end;
            } else if (c == u'/' && at(at_ + 1) == u'*') {
                const qsizetype end = text_.indexOf(QLatin1String("*/"), at_ + 2);
                at_ = end < 0 ? text_.size() : end + 2;
            } else {
                return;
            }
        }
    }

    Token next() {
        Token token;
        skipSpace(token);
        token.start = at_;
        if (at_ >= text_.size()) {
            return token;
        }
        const QChar c = at(at_);
        if (isNameStart(c)) {
            token.kind = Token::Kind::Name;
            take(token, [](QChar next) { return isNameStart(next) || next.isDigit(); });
        } else if (c.isDigit()) {
            token.kind = Token::Kind::Number;
            take(token, [](QChar next) { return next.isLetterOrNumber() || next == u'.'; });
        } else if (c == u'"' || c == u'\'' || c == u'`') {
            quoted(token, c);
        } else {
            token.kind = Token::Kind::Symbol;
            token.text = c;
            ++at_;
        }
        return token;
    }

    template <typename Accept>
    void take(Token& token, Accept accept) {
        while (at_ < text_.size() && accept(at(at_))) {
            token.text += at(at_++);
        }
    }

    void quoted(Token& token, QChar quote) {
        token.kind = Token::Kind::String;
        for (++at_; at_ < text_.size() && at(at_) != quote; ++at_) {
            if (at(at_) == u'\\') {
                ++at_;
                token.text += escaped(token);
            } else if (at(at_) == u'\n' && quote != u'`') {
                break;  // 沒有結尾引號 / The closing quote is missing.
            } else {
                token.dynamic = token.dynamic || (quote == u'`' && at(at_) == u'$' && at(at_ + 1) == u'{');
                token.text += at(at_);
            }
        }
        if (at(at_) != quote) {
            token.kind = Token::Kind::Symbol;
            return;
        }
        ++at_;
    }

    QChar escaped(Token& token) {
        const QChar c = at(at_);
        switch (c.unicode()) {
        case u'n': return u'\n';
        case u't': return u'\t';
        case u'r': return u'\r';
        case u'u':
        case u'x':
        case u'0':
        case u'b':
        case u'f':
        case u'v':
        case u'\n': token.dynamic = true; return c;  // 少用，不猜 / Rare, so do not guess.
        default: return c;
        }
    }

    const QString& text_;
    qsizetype at_ = 0;
};

struct Term {
    enum class Kind { Literal, Status, Body, Header };
    Kind kind = Kind::Literal;
    QString text;
    bool isString = false;
    /// Body 的每一步：QString 是物件的鍵，int 是陣列索引 / Steps into the body: a QString key or an int index.
    QVariantList path;
};

struct Statement {
    HttpHandlerChange::Kind kind = HttpHandlerChange::Kind::Set;
    QString name;
    QList<Term> value;
};

class Parser {
public:
    explicit Parser(const QString& script) : script_(script), tokens_(Lexer(script).run()) {}

    /// 看不懂時傳回 false，failed() 是那個敘述 / False when something is not understood; failed() is that statement.
    bool run() {
        while (peek().kind != Token::Kind::End) {
            if (symbol(u';')) {
                continue;
            }
            const qsizetype start = peek().start;
            const bool separated = at_ == 0 || peek().newLine || tokens_.at(at_ - 1).text == QLatin1String(";");
            if (!separated || !statement()) {
                failed_ = script_.mid(start).section(u'\n', 0, 0).trimmed().left(kMaxStatementChars);
                return false;
            }
        }
        return true;
    }

    const QList<Statement>& statements() const { return statements_; }
    QString failed() const { return failed_; }
    bool skippedTests() const { return skippedTests_; }

private:
    const Token& peek() const { return tokens_.at(at_); }

    // 只有真的符號才算，內容剛好是 ")" 的字串不算 / Only a real symbol counts, not a string that happens to be ")".
    bool symbol(QChar c) {
        if (peek().kind != Token::Kind::Symbol || peek().text != c) {
            return false;
        }
        ++at_;
        return true;
    }

    std::optional<QString> name() {
        return peek().kind == Token::Kind::Name ? std::optional(tokens_.at(at_++).text) : std::nullopt;
    }

    std::optional<QString> member() { return symbol(u'.') ? name() : std::nullopt; }

    std::optional<QString> plainString() {
        if (peek().kind != Token::Kind::String || peek().dynamic) {
            return std::nullopt;
        }
        return tokens_.at(at_++).text;
    }

    bool statement() {
        if (name() != QLatin1String("client")) {
            return false;
        }
        const std::optional<QString> part = member();
        if (part == QLatin1String("test") || part == QLatin1String("log") || part == QLatin1String("assert")) {
            skippedTests_ = true;
            return skipCall();
        }
        if (part != QLatin1String("global")) {
            return false;
        }
        const std::optional<QString> method = member();
        if (!method || !symbol(u'(')) {
            return false;
        }
        Statement result;
        if (*method == QLatin1String("clearAll")) {
            result.kind = HttpHandlerChange::Kind::ClearAll;
        } else {
            const std::optional<QString> variable = plainString();
            if (!variable || variable->isEmpty()) {
                return false;
            }
            result.name = *variable;
            if (*method == QLatin1String("clear")) {
                result.kind = HttpHandlerChange::Kind::Clear;
            } else if (*method != QLatin1String("set") || !symbol(u',') || !expression(result.value)) {
                return false;
            }
        }
        statements_.append(result);
        return symbol(u')');
    }

    /// 略過整個呼叫；裡面若設定變數就不能當作沒看到 / Skip a whole call. One that sets variables cannot be ignored.
    bool skipCall() {
        if (!symbol(u'(')) {
            return false;
        }
        for (int depth = 1; depth > 0; ++at_) {
            const Token& token = peek();
            if (token.kind == Token::Kind::End || (token.kind == Token::Kind::Name && token.text == QLatin1String("global"))) {
                return false;
            }
            if (token.kind == Token::Kind::Symbol) {
                depth += token.text == QLatin1String("(") ? 1 : token.text == QLatin1String(")") ? -1 : 0;
            }
        }
        return true;
    }

    bool expression(QList<Term>& terms) {
        do {
            Term term;
            if (!parseTerm(term)) {
                return false;
            }
            terms.append(term);
        } while (symbol(u'+'));
        // 字串開頭才一定是接字串；數字相加是另一回事 / Only a leading string always means joining; adding numbers differs.
        return terms.size() == 1 || terms.first().isString;
    }

    bool parseTerm(Term& term) {
        if (const std::optional<QString> text = plainString()) {
            term.text = *text;
            term.isString = true;
            return true;
        }
        if (peek().kind == Token::Kind::Number || peek().text == QLatin1String("-")) {
            return number(term);
        }
        const std::optional<QString> first = name();
        if (first == QLatin1String("true") || first == QLatin1String("false")) {
            term.text = *first;
            return true;
        }
        if (first != QLatin1String("response")) {
            return false;
        }
        const std::optional<QString> part = member();
        if (part == QLatin1String("status")) {
            term.kind = Term::Kind::Status;
            return true;
        }
        if (part == QLatin1String("body")) {
            term.kind = Term::Kind::Body;
            return bodyPath(term);
        }
        term.kind = Term::Kind::Header;
        if (part != QLatin1String("headers") || member() != QLatin1String("valueOf") || !symbol(u'(')) {
            return false;
        }
        const std::optional<QString> header = plainString();
        term.text = header.value_or(QString());
        return header && symbol(u')');
    }

    bool number(Term& term) {
        const bool negative = symbol(u'-');
        if (peek().kind != Token::Kind::Number) {
            return false;
        }
        const QString digits = tokens_.at(at_++).text;
        bool valid = false;
        digits.toDouble(&valid);
        // 0x10、1e3 這些寫法存成文字會和 JavaScript 不同 / 0x10 or 1e3 would become a different text in JavaScript.
        for (const QChar c : digits) {
            valid = valid && (c.isDigit() || c == u'.');
        }
        term.text = (negative ? QStringLiteral("-") : QString()) + digits;
        return valid;
    }

    bool bodyPath(Term& term) {
        for (;;) {
            if (symbol(u'.')) {
                const std::optional<QString> key = name();
                if (!key) {
                    return false;
                }
                term.path.append(*key);
            } else if (symbol(u'[')) {
                bool index = false;
                if (const std::optional<QString> key = plainString()) {
                    term.path.append(*key);
                } else if (const int value = peek().text.toInt(&index); index && peek().kind == Token::Kind::Number) {
                    term.path.append(value);
                    ++at_;
                } else {
                    return false;
                }
                if (!symbol(u']')) {
                    return false;
                }
            } else {
                // 接著呼叫方法（例如 .trim()）就不是取值了 / A method call such as .trim() is more than reading a value.
                return peek().text != QLatin1String("(") || peek().kind != Token::Kind::Symbol;
            }
        }
    }

    const QString& script_;
    QList<Token> tokens_;
    qsizetype at_ = 0;
    QList<Statement> statements_;
    QString failed_;
    bool skippedTests_ = false;
};

/// 回應的值；JSON 本文只解析一次 / The response's values; a JSON body is parsed once.
class Values {
public:
    explicit Values(const HttpResponseData& response) : response_(response) {}

    std::optional<QString> text(const QList<Term>& terms) {
        QString result;
        for (const Term& term : terms) {
            const std::optional<QString> part = text(term, terms.size() > 1);
            if (!part) {
                return std::nullopt;
            }
            result += *part;
        }
        return result;
    }

private:
    std::optional<QString> text(const Term& term, bool joined) {
        switch (term.kind) {
        case Term::Kind::Literal: return term.text;
        case Term::Kind::Status: return QString::number(response_.status);
        case Term::Kind::Header: {
            const QString value = httpHeaderValue(response_.headers, term.text);
            return value.isEmpty() ? std::nullopt : std::optional(value);
        }
        case Term::Kind::Body: return bodyText(term.path, joined);
        }
        return std::nullopt;
    }

    std::optional<QString> bodyText(const QVariantList& path, bool joined) {
        if (path.isEmpty()) {
            return QString::fromUtf8(response_.body);
        }
        QJsonValue value = json();
        for (const QVariant& step : path) {
            value = step.typeId() == QMetaType::Int ? value.toArray().at(step.toInt()) : value.toObject().value(step.toString());
        }
        if (value.isObject() || value.isArray()) {
            // JavaScript 接字串時會變成 [object Object]，沒有人要那個 / Joined in JavaScript this becomes [object Object],
            // which nobody wants.
            const QJsonDocument document = value.isObject() ? QJsonDocument(value.toObject()) : QJsonDocument(value.toArray());
            return joined ? std::nullopt : std::optional(QString::fromUtf8(document.toJson(QJsonDocument::Compact)));
        }
        if (value.isNull() || value.isUndefined()) {
            return std::nullopt;
        }
        return value.toVariant().toString();
    }

    QJsonValue json() {
        if (!json_) {
            const QJsonDocument document = QJsonDocument::fromJson(response_.body);
            json_ = document.isArray() ? QJsonValue(document.array()) : QJsonValue(document.object());
        }
        return *json_;
    }

    const HttpResponseData& response_;
    std::optional<QJsonValue> json_;
};

}  // namespace

HttpHandlerResult runHttpHandler(const QString& script, const HttpResponseData& response) {
    HttpHandlerResult result;
    Parser parser(script);
    if (!parser.run()) {
        result.notes.append(tr("The response handler was not run, because this line is not supported: %1").arg(parser.failed()));
        return result;
    }
    Values values(response);
    QStringList set;
    QStringList missing;
    for (const Statement& statement : parser.statements()) {
        if (statement.kind != HttpHandlerChange::Kind::Set) {
            result.changes.append({statement.kind, statement.name, {}});
        } else if (const std::optional<QString> value = values.text(statement.value)) {
            result.changes.append({statement.kind, statement.name, *value});
            set.append(statement.name);
        } else {
            missing.append(statement.name);
        }
    }
    if (!set.isEmpty()) {
        result.notes.append(tr("Variables set for later requests: %1").arg(set.join(QStringLiteral(", "))));
    }
    if (!missing.isEmpty()) {
        result.notes.append(tr("The response has no value for: %1").arg(missing.join(QStringLiteral(", "))));
    }
    if (parser.skippedTests()) {
        result.notes.append(tr("client.test, client.log and client.assert are skipped."));
    }
    return result;
}

void applyHttpHandlerChanges(const QList<HttpHandlerChange>& changes, QHash<QString, QString>* values) {
    for (const HttpHandlerChange& change : changes) {
        switch (change.kind) {
        case HttpHandlerChange::Kind::Set: values->insert(change.name, change.value); break;
        case HttpHandlerChange::Kind::Clear: values->remove(change.name); break;
        case HttpHandlerChange::Kind::ClearAll: values->clear(); break;
        }
    }
}

}  // namespace je
