#include "core/JsonPathQuery.h"

#include <QCoreApplication>

#include <algorithm>
#include <utility>

namespace je::jsonpath {
namespace {

// 分別限制中間展開、走訪與最後顯示的資料。即使最後一步沒有結果，也不能無限重複掃描。
// Bound intermediate expansion, visits and retained display data separately, even if the last step is empty.
constexpr int kMaxIntermediate = 32768;
constexpr int kMaxMatches = 1000;
constexpr int kMaxVisits = 2000000;
constexpr int kMaxPaths = 512 * 1024;
constexpr int kPreviewLength = 120;

QString tr(const char* message) {
    return QCoreApplication::translate("JsonPath", message);
}

struct Range {
    int first;
    int stop;
    int step;

    bool contains(int index) const {
        const bool inside = step > 0 ? first <= index && index < stop : first >= index && index > stop;
        return inside && (index - first) % step == 0;
    }
};

Range sliceRange(const Slice& slice, int count) {
    const bool reverse = slice.step < 0;
    const auto bound = [count, reverse](std::optional<int> endpoint, int fallback) {
        if (!endpoint) {
            return fallback;
        }
        const int offset = *endpoint < 0 ? count + *endpoint : *endpoint;
        return reverse ? std::clamp(offset, -1, count - 1) : std::clamp(offset, 0, count);
    };
    // 反向切片的省略終點在首項之前。明寫 -1 則是最後一項。
    // In reverse slices an omitted stop is before the first element, while an explicit -1 names the last.
    return {bound(slice.start, reverse ? count - 1 : 0), bound(slice.end, reverse ? -1 : count), slice.step};
}

void appendName(QString& path, const QString& name) {
    path += QStringLiteral("['");
    constexpr QStringView controls(u"\b\f\n\r\t");
    constexpr QStringView escapes(u"bfnrt");
    for (const auto ch : name) {
        if (ch == u'\\' || ch == u'\'') {
            path += u'\\';
            path += ch;
        } else if (ch < u' ') {
            const auto i = controls.indexOf(ch);
            if (i >= 0) {
                path += u'\\';
                path += escapes[i];
            } else {
                path += QStringLiteral("\\u%1").arg(static_cast<int>(ch.unicode()), 4, 16, u'0');
            }
        } else {
            path += ch;
        }
    }
    path += QStringLiteral("']");
}

QString preview(QStringView text) {
    const bool shorten = text.size() > kPreviewLength;
    QString sample = text.left(kPreviewLength).toString();
    sample.replace(u'\n', u' ').replace(u'\r', u' ').replace(u'\t', u' ');
    if (shorten) {
        if (sample.back().isHighSurrogate()) {
            sample.chop(1);
        }
        sample += u'…';
    }
    return sample;
}

class Evaluator {
public:
    Evaluator(QStringView text, QStringView expression, const QList<Node>& nodes, const Query& query,
              JsonPathResult& result, const std::atomic_bool& cancelled)
        : text_(text), nodes_(nodes), query_(query), result_(result), budget_{expression, result.error, cancelled, kMaxVisits} {}

    bool run() {
        QList<int> current{0};
        for (const auto& step : query_.steps) {
            if (current.isEmpty()) {
                break;
            }
            budget_.offset = step.offset;
            const int limit = &step == &query_.steps.constLast() ? kMaxMatches : kMaxIntermediate;
            QList<int> next;
            if (!advance(step, current, limit, next)) {
                return false;
            }
            current = std::move(next);
        }
        return materialize(current);
    }

private:
    bool advance(const Step& step, const QList<int>& current, int limit, QList<int>& next) {
        for (int start : current) {
            const int after = step.recursive ? nodes_[start].after : start + 1;
            for (int parent = start; parent < after; ++parent) {
                for (const auto& selector : step.selectors) {
                    if (!budget_.charge() || !select(parent, selector, limit, next)) {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    bool select(int parent, const Selector& selector, int limit, QList<int>& next) {
        const auto& node = nodes_[parent];
        const auto* name = std::get_if<QString>(&selector);
        const auto* index = std::get_if<int>(&selector);
        const auto* slice = std::get_if<Slice>(&selector);
        if (node.last < 0 || (name && node.type != JsonPathType::Object)
            || ((index || slice) && node.type != JsonPathType::Array)) {
            return true;
        }
        const int count = nodes_[node.last].ordinal + 1;
        Range range = slice ? sliceRange(*slice, count) : Range{0, count, 1};
        if (index) {
            const int position = *index < 0 ? count + *index : *index;
            if (position < 0 || position >= count) {
                return true;
            }
            range = {position, position + 1, 1};
        }
        const bool reverse = range.step < 0;
        int child = reverse ? node.last : parent + 1;
        while (child >= 0 && child < node.after) {
            const auto& item = nodes_[child];
            if (!budget_.charge()) {
                return false;
            }
            if ((reverse && item.ordinal <= range.stop) || (!reverse && item.ordinal >= range.stop)) {
                break;
            }
            if (range.contains(item.ordinal) && !append(selector, child, limit, next)) {
                return false;
            }
            child = reverse ? item.previous : item.after;
        }
        return true;
    }

    bool append(const Selector& selector, int child, int limit, QList<int>& next) {
        if (const auto* name = std::get_if<QString>(&selector)) {
            const auto& key = nodes_[child].key;
            if (key.size() != name->size()) {
                return true;
            }
            if (!budget_.charge(static_cast<int>(key.size()))) {
                return false;
            }
            if (key != *name) {
                return true;
            }
        } else if (const auto* filter = std::get_if<Filter>(&selector)) {
            const auto keep = testFilter(filter->predicate, child, text_, nodes_, query_, budget_);
            if (!keep || !*keep) {
                return keep.has_value();
            }
        }
        if (next.size() >= limit) {
            return budget_.fail(tr("JSONPath exceeded %1 results in one step. Narrow the query.").arg(limit));
        }
        next.append(child);
        return true;
    }

    bool normalizedPath(int id, QString& path) {
        QList<int> chain;
        for (int current = id; current != 0; current = nodes_[current].parent) {
            chain.append(current);
        }
        path = QStringLiteral("$");
        while (!chain.isEmpty()) {
            const auto& item = nodes_[chain.takeLast()];
            if (nodes_[item.parent].type == JsonPathType::Array) {
                path += QStringLiteral("[%1]").arg(item.ordinal);
            } else {
                if (item.key.size() + path.size() > kMaxExpression) {
                    return false;
                }
                appendName(path, item.key);
            }
            if (path.size() > kMaxExpression) {
                return false;
            }
        }
        pathBudget_ -= static_cast<int>(path.size());
        return pathBudget_ >= 0;
    }

    bool materialize(const QList<int>& selected) {
        result_.matches.reserve(selected.size());
        for (int id : selected) {
            if (budget_.cancelled.load(std::memory_order_relaxed)) {
                return false;
            }
            QString path;
            if (!normalizedPath(id, path)) {
                return budget_.fail(tr("Result paths are too long. Narrow the query."));
            }
            const auto& node = nodes_[id];
            const auto source = text_.sliced(node.start, node.end - node.start);
            result_.matches.append({node.start, node.end, node.line, node.type, std::move(path), preview(source)});
        }
        return true;
    }

    QStringView text_;
    const QList<Node>& nodes_;
    const Query& query_;
    JsonPathResult& result_;
    Budget budget_;
    int pathBudget_ = kMaxPaths;
};

}  // namespace

bool Budget::fail(const QString& reason) {
    error = expressionError(expression, offset, reason);
    return false;
}

bool Budget::charge(int units) {
    if (cancelled.load(std::memory_order_relaxed)) {
        return false;
    }
    remaining -= units;
    return remaining >= 0 || fail(tr("This query is too expensive. Narrow it before trying again."));
}

}  // namespace je::jsonpath

namespace je {

JsonPathResult evaluateJsonPath(const QString& text, const QString& expression, bool comments, const std::atomic_bool& cancelled) {
    JsonPathResult result;
    jsonpath::Query query;
    QList<jsonpath::Node> nodes;
    if (cancelled.load()) {
        result.cancelled = true;
        return result;
    }
    if (jsonpath::compile(expression, query, result.error, cancelled)
        && jsonpath::parseDocument(text, comments, &nodes, result.error, cancelled)) {
        jsonpath::Evaluator(text, expression, nodes, query, result, cancelled).run();
    }
    if (cancelled.load()) {
        result = {};
        result.cancelled = true;
    } else if (!result.ok()) {
        result.matches.clear();
    }
    return result;
}

}  // namespace je
