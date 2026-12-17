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

using Selector = std::variant<QString, int, Wildcard, Slice>;

struct Step {
    int offset = 0;
    bool recursive = false;
    QList<Selector> selectors;
};

struct Query {
    QList<Step> steps;
};

JsonPathError expressionError(QStringView expression, int offset, const QString& reason);
bool compile(QStringView expression, Query& query, JsonPathError& error, const std::atomic_bool& cancelled);

}  // namespace je::jsonpath
