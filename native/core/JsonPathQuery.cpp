#include "core/JsonPathQuery.h"

#include <QCoreApplication>

#include <limits>
#include <utility>

namespace je::jsonpath {
namespace {

QString tr(const char* message) {
    return QCoreApplication::translate("JsonPath", message);
}

bool digit(QChar ch) {
    return ch >= u'0' && ch <= u'9';
}

bool nameStart(QChar ch) {
    return ch == u'_' || (ch >= u'a' && ch <= u'z') || (ch >= u'A' && ch <= u'Z') || ch.unicode() >= 0x80;
}

class Compiler {
public:
    Compiler(QStringView text, Query& query, JsonPathError& error, const std::atomic_bool& cancelled)
        : text_(text), query_(query), error_(error), cancelled_(cancelled) {}

    bool run() {
        if (text_.size() > kMaxExpression) {
            return fail(tr("Use at most %1 characters in a JSONPath query.").arg(kMaxExpression));
        }
        space();
        if (!take(u'$')) {
            return fail(tr("Start a JSONPath query with $."));
        }
        space();
        while (cursor_ < text_.size() && !cancelled_.load(std::memory_order_relaxed)) {
            if (query_.steps.size() >= kMaxSteps) {
                return fail(tr("Too many JSONPath steps."));
            }
            Step next;
            next.offset = cursor_;
            if (!step(next)) {
                return false;
            }
            query_.steps.append(std::move(next));
            space();
        }
        return !cancelled_.load();
    }

private:
    bool fail(const QString& reason) {
        error_ = expressionError(text_, cursor_, reason);
        return false;
    }

    QChar peek() const { return cursor_ == text_.size() ? QChar() : text_[cursor_]; }

    bool take(QChar ch) {
        if (peek() != ch) {
            return false;
        }
        ++cursor_;
        return true;
    }

    void space() {
        while (peek() == u' ' || peek() == u'\t' || peek() == u'\r' || peek() == u'\n') {
            ++cursor_;
        }
    }

    bool name(QString& key) {
        const int start = cursor_;
        if (!nameStart(peek())) {
            return fail(tr("Expected a member name or wildcard."));
        }
        while (nameStart(peek()) || digit(peek())) {
            if (peek().isHighSurrogate()) {
                ++cursor_;
                if (!peek().isLowSurrogate()) {
                    return fail(tr("Invalid Unicode in member name."));
                }
            } else if (peek().isLowSurrogate()) {
                return fail(tr("Invalid Unicode in member name."));
            }
            ++cursor_;
        }
        key = text_.sliced(start, cursor_ - start).toString();
        return true;
    }

    bool integer(int& value) {
        const bool negative = take(u'-');
        if (!digit(peek())) {
            return fail(tr("Expected an integer index."));
        }
        if (take(u'0')) {
            value = 0;
            return (!negative && !digit(peek())) || fail(tr("Invalid integer index."));
        }
        qint64 number = 0;
        while (digit(peek())) {
            number = number * 10 + peek().digitValue();
            if (number > std::numeric_limits<int>::max()) {
                return fail(tr("Integer index is out of range."));
            }
            ++cursor_;
        }
        value = static_cast<int>(negative ? -number : number);
        return true;
    }

    bool numberOrSlice(Selector& result) {
        Slice slice;
        if (peek() != u':') {
            if (!integer(slice.start.emplace())) {
                return false;
            }
            space();
        }
        if (!take(u':')) {
            result = *slice.start;
            return true;
        }
        space();
        if ((digit(peek()) || peek() == u'-') && !integer(slice.end.emplace())) {
            return false;
        }
        space();
        if (take(u':')) {
            space();
            if ((digit(peek()) || peek() == u'-') && !integer(slice.step)) {
                return false;
            }
            if (slice.step == 0) {
                return fail(tr("A slice step cannot be zero."));
            }
        }
        result = slice;
        return true;
    }

    bool selector(Selector& result) {
        if (take(u'*')) {
            result = Wildcard{};
            return true;
        }
        if (peek() == u'\'' || peek() == u'"') {
            return readString(text_, cursor_, &result.emplace<QString>(), cancelled_) || fail(tr("Invalid quoted name."));
        }
        if (peek() == u':' || peek() == u'-' || digit(peek())) {
            return numberOrSlice(result);
        }
        return fail(tr("Expected a name, index, slice, wildcard or filter."));
    }

    bool bracket(Step& step) {
        do {
            if (++selectors_ > kMaxSelectors) {
                return fail(tr("Too many JSONPath selectors."));
            }
            space();
            Selector item;
            if (!selector(item)) {
                return false;
            }
            step.selectors.append(std::move(item));
            space();
        } while (take(u','));
        return take(u']') || fail(tr("Expected a comma or closing ]."));
    }

    bool step(Step& next) {
        if (take(u'[')) {
            return bracket(next);
        }
        if (!take(u'.')) {
            return fail(tr("Expected . or [ after a JSONPath step."));
        }
        next.recursive = take(u'.');
        if (next.recursive && take(u'[')) {
            return bracket(next);
        }
        // 點記法與中括號都編譯成相同的選取器，求值時不再解析字串。
        // Dot and bracket notation compile to the same selectors. Evaluation never reparses query text.
        if (++selectors_ > kMaxSelectors) {
            return fail(tr("Too many JSONPath selectors."));
        }
        if (take(u'*')) {
            next.selectors.append(Wildcard{});
        } else {
            QString key;
            if (!name(key)) {
                return false;
            }
            next.selectors.append(std::move(key));
        }
        return true;
    }

    QStringView text_;
    Query& query_;
    JsonPathError& error_;
    const std::atomic_bool& cancelled_;
    int cursor_ = 0;
    int selectors_ = 0;
};

}  // namespace

JsonPathError expressionError(QStringView text, int offset, const QString& reason) {
    int line = 1;
    int start = 0;
    for (int i = 0; i < offset; ++i) {
        if (text[i] == u'\n' || text[i] == u'\r') {
            if (text[i] == u'\r' && i + 1 < offset && text[i + 1] == u'\n') {
                ++i;
            }
            ++line;
            start = i + 1;
        }
    }
    const int column = offset - start + 1;
    return {JsonPathError::Source::Expression, offset, line, column,
            tr("JSONPath at line %1, column %2 — %3").arg(line).arg(column).arg(reason)};
}

bool compile(QStringView expression, Query& query, JsonPathError& error, const std::atomic_bool& cancelled) {
    return Compiler(expression, query, error, cancelled).run();
}

}  // namespace je::jsonpath
