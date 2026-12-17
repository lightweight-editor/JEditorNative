#pragma once

#include "core/JsonPathInternal.h"

#include <optional>
#include <variant>

namespace je::jsonpath {

inline constexpr int kMaxExpression = 2048;
inline constexpr int kMaxSteps = 128;
inline constexpr int kMaxSelectors = 256;

struct Wildcard {};
struct Slice {
    std::optional<int> start;
    std::optional<int> end;
    int step = 1;
};

struct Filter {
    int predicate = -1;
};

using Selector = std::variant<QString, int, Wildcard, Slice, Filter>;
using Member = std::variant<QString, int>;

struct Reference {
    bool root = false;
    QList<Member> members;
};

struct Missing {};
struct Null {};
struct Collection {};
struct Decimal {
    int sign = 0;
    int magnitude = 0;
    QString digits;
};

using Value = std::variant<Missing, Null, Collection, bool, Decimal, QString>;
using Operand = std::variant<Reference, Value>;
enum class Relation { Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual };
enum class Logic { And, Or };

struct Comparison {
    Operand left;
    Relation relation;
    Operand right;
};
struct Negation {
    int child;
};
struct Logical {
    Logic operation;
    int left;
    int right;
};

// 單獨的路徑測試存在性。比較時，缺少成員、null 與布林 false 是不同的值。
// A reference by itself tests existence. In comparisons missing, null and false are distinct.
using Predicate = std::variant<Reference, Comparison, Negation, Logical>;

struct Step {
    int offset = 0;
    bool recursive = false;
    QList<Selector> selectors;
};

struct Query {
    QList<Step> steps;
    QList<Predicate> predicates;
};

struct Budget {
    QStringView expression;
    JsonPathError& error;
    const std::atomic_bool& cancelled;
    int remaining;
    int offset = 0;
    bool fail(const QString& reason);
    bool charge(int units = 1);
};

std::optional<Decimal> decimal(QStringView text);
std::optional<bool> testFilter(int predicate, int candidate, QStringView text, const QList<Node>& nodes, const Query& query,
                               Budget& budget);

JsonPathError expressionError(QStringView expression, int offset, const QString& reason);
bool compile(QStringView expression, Query& query, JsonPathError& error, const std::atomic_bool& cancelled);

}  // namespace je::jsonpath
