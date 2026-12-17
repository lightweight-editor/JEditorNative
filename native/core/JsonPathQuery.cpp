#include "core/JsonPathQuery.h"

#include <QCoreApplication>

#include <limits>
#include <utility>

namespace je::jsonpath {
namespace {

constexpr int kMaxPredicates = 128;
constexpr int kMaxFilterDepth = 32;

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

    bool token(QStringView value) {
        if (!text_.sliced(cursor_).startsWith(value)) {
            return false;
        }
        cursor_ += static_cast<int>(value.size());
        return true;
    }

    bool reference(Reference& value) {
        value.root = text_[cursor_++] == u'$';
        space();
        while (peek() == u'.' || peek() == u'[') {
            if (value.members.size() >= kMaxSteps) {
                return fail(tr("Too many JSONPath steps."));
            }
            Member member;
            if (take(u'.')) {
                if (!name(member.emplace<QString>())) {
                    return false;
                }
            } else {
                ++cursor_;
                space();
                if (peek() == u'\'' || peek() == u'"') {
                    if (!readString(text_, cursor_, &member.emplace<QString>(), cancelled_)) {
                        return fail(tr("Invalid quoted name."));
                    }
                } else if (!integer(member.emplace<int>())) {
                    return false;
                }
                space();
                if (!take(u']')) {
                    return fail(tr("Use a single name or index in a filter reference."));
                }
            }
            value.members.append(std::move(member));
            space();
        }
        return true;
    }

    bool operand(Operand& result) {
        space();
        if (peek() == u'@' || peek() == u'$') {
            return reference(result.emplace<Reference>());
        }
        auto& value = result.emplace<Value>();
        if (peek() == u'\'' || peek() == u'"') {
            return readString(text_, cursor_, &value.emplace<QString>(), cancelled_) || fail(tr("Invalid quoted string in filter."));
        }
        if (digit(peek()) || peek() == u'-') {
            const int start = cursor_;
            if (!readNumber(text_, cursor_, cancelled_)) {
                return fail(tr("Invalid JSON number."));
            }
            const auto number = decimal(text_.sliced(start, cursor_ - start));
            if (!number) {
                return fail(tr("A number exceeds the JSONPath comparison limit."));
            }
            value = *number;
        } else if (token(u"true")) {
            value = true;
        } else if (token(u"false")) {
            value = false;
        } else if (token(u"null")) {
            value = Null{};
        } else {
            return fail(tr("Expected a value, @ or $ in the filter."));
        }
        return true;
    }

    std::optional<Relation> comparison() {
        static constexpr std::pair<QStringView, Relation> comparisons[]{
            {u"==", Relation::Equal}, {u"!=", Relation::NotEqual}, {u"<=", Relation::LessEqual},
            {u">=", Relation::GreaterEqual}, {u"<", Relation::Less}, {u">", Relation::Greater}};
        for (const auto& [symbol, operation] : comparisons) {
            if (token(symbol)) {
                return operation;
            }
        }
        return std::nullopt;
    }

    bool addPredicate(Predicate predicate, int& index) {
        if (query_.predicates.size() >= kMaxPredicates) {
            return fail(tr("The JSONPath filter is too complex."));
        }
        index = static_cast<int>(query_.predicates.size());
        query_.predicates.append(std::move(predicate));
        return true;
    }

    bool test(int& result, int depth) {
        if (depth > kMaxFilterDepth) {
            return fail(tr("The JSONPath filter is too complex."));
        }
        space();
        if (take(u'!')) {
            int child = -1;
            return test(child, depth + 1) && addPredicate(Negation{child}, result);
        }
        if (take(u'(')) {
            if (!logical(result, Logic::Or, depth + 1)) {
                return false;
            }
            return take(u')') || fail(tr("Expected a closing ) in the filter."));
        }
        Operand left;
        if (!operand(left)) {
            return false;
        }
        space();
        if (const auto relation = comparison()) {
            Operand right;
            return operand(right) && addPredicate(Comparison{std::move(left), *relation, std::move(right)}, result);
        }
        if (auto* path = std::get_if<Reference>(&left)) {
            return addPredicate(std::move(*path), result);
        }
        return fail(tr("A filter needs a comparison or a field reference."));
    }

    bool logical(int& result, Logic operation, int depth) {
        // OR 的運算元先解析成 AND 群組，保留一般的布林優先順序。
        // Parse each OR operand as an AND group to preserve boolean precedence.
        const auto term = [this, operation, depth](int& child) {
            return operation == Logic::Or ? logical(child, Logic::And, depth) : test(child, depth);
        };
        if (!term(result)) {
            return false;
        }
        space();
        while (token(operation == Logic::And ? u"&&" : u"||")) {
            int right = -1;
            if (!term(right) || !addPredicate(Logical{operation, result, right}, result)) {
                return false;
            }
            space();
        }
        return true;
    }

    bool selector(Selector& result) {
        if (take(u'?')) {
            return logical(result.emplace<Filter>().predicate, Logic::Or, 0);
        }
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
