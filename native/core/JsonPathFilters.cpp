#include "core/JsonPathQuery.h"

#include <QCoreApplication>

namespace je::jsonpath {

namespace {

constexpr int kNumberLength = 1024;
constexpr int kMaxExponent = 1000000000;

QString tr(const char* message) {
    return QCoreApplication::translate("JsonPath", message);
}

int compare(const Decimal& left, const Decimal& right) {
    if (left.sign != right.sign) {
        return left.sign < right.sign ? -1 : 1;
    }
    if (left.magnitude != right.magnitude) {
        return left.sign * (left.magnitude < right.magnitude ? -1 : 1);
    }
    return left.sign * QString::compare(left.digits, right.digits);
}

char32_t nextCodePoint(QStringView text, int& cursor) {
    const QChar first = text[cursor++];
    return first.isHighSurrogate() ? QChar::surrogateToUcs4(first, text[cursor++]) : first.unicode();
}

int compare(QStringView left, QStringView right) {
    int i = 0;
    int j = 0;
    while (i < left.size() && j < right.size()) {
        const auto a = nextCodePoint(left, i);
        const auto b = nextCodePoint(right, j);
        if (a != b) {
            return a < b ? -1 : 1;
        }
    }
    return (i < left.size()) - (j < right.size());
}

bool matches(int order, Relation relation) {
    switch (relation) {
    case Relation::Equal: return order == 0;
    case Relation::NotEqual: return order != 0;
    case Relation::Less: return order < 0;
    case Relation::LessEqual: return order <= 0;
    case Relation::Greater: return order > 0;
    case Relation::GreaterEqual: return order >= 0;
    }
    return false;
}

class FilterEvaluator {
public:
    FilterEvaluator(QStringView text, const QList<Node>& nodes, const Query& query, Budget& budget)
        : text_(text), nodes_(nodes), query_(query), budget_(budget) {}

    std::optional<bool> test(int predicate, int current) {
        if (!budget_.charge()) {
            return std::nullopt;
        }
        const auto& node = query_.predicates[predicate];
        if (const auto* exists = std::get_if<Reference>(&node)) {
            int id = -1;
            if (!resolve(*exists, current, id)) {
                return std::nullopt;
            }
            return id >= 0;
        }
        if (const auto* compare = std::get_if<Comparison>(&node)) {
            return comparison(*compare, current);
        }
        if (const auto* negation = std::get_if<Negation>(&node)) {
            const auto child = test(negation->child, current);
            return child ? std::optional<bool>(!*child) : std::nullopt;
        }
        const auto& logical = std::get<Logical>(node);
        const auto left = test(logical.left, current);
        if (!left || *left == (logical.operation == Logic::Or)) {
            return left;
        }
        return test(logical.right, current);
    }

private:
    bool resolve(const Reference& reference, int current, int& id) {
        id = reference.root ? 0 : current;
        for (const auto& member : reference.members) {
            const auto& parent = nodes_[id];
            const auto* name = std::get_if<QString>(&member);
            if (parent.last < 0 || (name != nullptr) != (parent.type == JsonPathType::Object)) {
                id = -1;
                return true;
            }
            const int position = name ? 0 : std::get<int>(member);
            const int index = position >= 0 ? position : nodes_[parent.last].ordinal + 1 + position;
            int child = id + 1;
            id = -1;
            // 篩選器中的單一路徑在來源順序取第一個同名鍵。一般查詢會保留所有同名結果。
            // A singular filter reference uses the first matching key in source order. Selectors retain every duplicate.
            while (child < parent.after) {
                const auto& item = nodes_[child];
                const int cost = name && name->size() == item.key.size() ? static_cast<int>(name->size()) : 0;
                if (!budget_.charge(1 + cost)) {
                    return false;
                }
                if (name ? item.key == *name : index == item.ordinal) {
                    id = child;
                    break;
                }
                child = item.after;
            }
            if (id == -1) {
                return true;
            }
        }
        return true;
    }

    bool value(const Operand& operand, int current, Value& out) {
        if (const auto* literal = std::get_if<Value>(&operand)) {
            out = *literal;
            return true;
        }
        int id = -1;
        if (!resolve(std::get<Reference>(operand), current, id)) {
            return false;
        }
        if (id < 0) {
            out = Missing{};
            return true;
        }
        const auto& node = nodes_[id];
        const auto raw = text_.sliced(node.start, node.end - node.start);
        switch (node.type) {
        case JsonPathType::Object:
        case JsonPathType::Array:
            out = Collection{};
            return true;
        case JsonPathType::Boolean:
            out = raw == u"true";
            return true;
        case JsonPathType::Null:
            out = Null{};
            return true;
        case JsonPathType::Number:
            if (const auto number = decimal(raw)) {
                out = *number;
                return budget_.charge(node.end - node.start);
            }
            return budget_.fail(tr("A number exceeds the JSONPath comparison limit."));
        case JsonPathType::String: {
            int offset = node.start;
            return budget_.charge(node.end - node.start) && readString(text_, offset, &out.emplace<QString>(), budget_.cancelled);
        }
        }
        return false;
    }

    std::optional<bool> comparison(const Comparison& predicate, int current) {
        Value left;
        Value right;
        if (!value(predicate.left, current, left) || !value(predicate.right, current, right)) {
            return std::nullopt;
        }
        const auto op = predicate.relation;
        if (left.index() != right.index()) {
            return op == Relation::NotEqual;
        }
        if (const auto* number = std::get_if<Decimal>(&left)) {
            return matches(compare(*number, std::get<Decimal>(right)), op);
        }
        if (const auto* string = std::get_if<QString>(&left)) {
            return matches(compare(*string, std::get<QString>(right)), op);
        }
        if (std::holds_alternative<Collection>(left)) {
            budget_.fail(tr("JSONPath compares only individual values."));
            return std::nullopt;
        }
        const auto* boolean = std::get_if<bool>(&left);
        const bool equal = !boolean || *boolean == std::get<bool>(right);
        return (op == Relation::Equal && equal) || (op == Relation::NotEqual && !equal);
    }

    QStringView text_;
    const QList<Node>& nodes_;
    const Query& query_;
    Budget& budget_;
};

}  // namespace

std::optional<Decimal> decimal(QStringView text) {
    // 保留十進位有效數字及小數點位置，避免用 double 比較時讓相鄰的大整數相等。
    // Retain significant decimal digits and the decimal point position. Adjacent large integers must remain distinct.
    if (text.size() > kNumberLength) {
        return std::nullopt;
    }
    const bool negative = text.startsWith(u'-');
    if (negative) {
        text = text.sliced(1);
    }
    int exponent = 0;
    const auto marker = text.indexOf(u'e', 0, Qt::CaseInsensitive);
    if (marker >= 0) {
        bool ok = false;
        exponent = text.sliced(marker + 1).toInt(&ok);
        if (!ok || exponent < -kMaxExponent || exponent > kMaxExponent) {
            return std::nullopt;
        }
        text = text.first(marker);
    }
    QString digits = text.toString();
    const auto point = digits.indexOf(u'.');
    const int magnitude = static_cast<int>(point < 0 ? digits.size() : point) + exponent;
    digits.remove(u'.');
    int first = 0;
    while (first < digits.size() && digits[first] == u'0') {
        ++first;
    }
    if (first == digits.size()) {
        return Decimal{};
    }
    while (digits.endsWith(u'0')) {
        digits.chop(1);
    }
    return Decimal{negative ? -1 : 1, magnitude - first, digits.mid(first)};
}

std::optional<bool> testFilter(int predicate, int candidate, QStringView text, const QList<Node>& nodes, const Query& query,
                               Budget& budget) {
    return FilterEvaluator(text, nodes, query, budget).test(predicate, candidate);
}

}  // namespace je::jsonpath
