#include "core/ProfileQuery.h"

#include <QFileInfo>

#include <algorithm>

namespace je {

namespace {

constexpr int kHotspots = 8;

template<class T>
int compare(T left, T right) {
    return left < right ? -1 : (right < left ? 1 : 0);
}

int orderBy(const ProfileReport& report, ProfileColumn column, const ProfileRow& left, const ProfileRow& right) {
    switch (column) {
    case ProfileColumn::Name:
        return report.functions[left.function].name.compare(report.functions[right.function].name, Qt::CaseInsensitive);
    case ProfileColumn::Calls: return compare(left.timing.calls, right.timing.calls);
    case ProfileColumn::Self: return compare(left.timing.selfSeconds, right.timing.selfSeconds);
    case ProfileColumn::Total: return compare(left.timing.totalSeconds, right.timing.totalSeconds);
    case ProfileColumn::Source: return left.source.compare(right.source, Qt::CaseInsensitive);
    case ProfileColumn::Count: break;
    }
    return 0;
}

QString source(const ProfileFunction& function) {
    return function.path.isEmpty() ? QString() : QFileInfo(function.path).fileName() + u':' + QString::number(function.line);
}

void functions(const ProfileReport& report, const ProfileQuery& query, const std::atomic_bool& cancel, ProfileSelection& result) {
    const auto filter = query.filter.trimmed();
    for (int index = 0; index < report.functions.size() && !cancel; ++index) {
        const auto& node = report.functions[index];
        if ((query.projectOnly && !node.inProject) || (!filter.isEmpty() && !node.name.contains(filter, Qt::CaseInsensitive)
                                                       && !node.path.contains(filter, Qt::CaseInsensitive))) {
            continue;
        }
        result.rows.append({index, node.timing, source(node)});
        result.hotspots.append(index);
    }
    auto& hot = result.hotspots;
    const int count = std::min(kHotspots, static_cast<int>(hot.size()));
    std::partial_sort(hot.begin(), hot.begin() + count, hot.end(), [&](int a, int b) {
        return report.functions[a].timing.selfSeconds > report.functions[b].timing.selfSeconds;
    });
    hot.resize(count);
}

}  // namespace

ProfileSelection queryProfile(const ProfileReport& report, const ProfileQuery& query, const std::atomic_bool& cancel) {
    ProfileSelection result;
    if (query.scope == ProfileQuery::Scope::Functions) {
        functions(report, query, cancel, result);
    } else if (query.focus >= 0 && query.focus < report.functions.size()) {
        const auto& selected = report.functions[query.focus];
        const bool callers = query.scope == ProfileQuery::Scope::Callers;
        for (const auto index : callers ? selected.incoming : selected.outgoing) {
            if (cancel) {
                return {};
            }
            const auto& edge = report.edges[index];
            const int id = callers ? edge.caller : edge.callee;
            result.rows.append({id, edge.timing, source(report.functions[id])});
        }
    }
    if (cancel) {
        return {};
    }
    std::sort(result.rows.begin(), result.rows.end(), [&](const ProfileRow& left, const ProfileRow& right) {
        const auto cmp = orderBy(report, query.column, left, right);
        if (cmp == 0) {
            return left.function < right.function;
        }
        return query.order == Qt::AscendingOrder ? cmp < 0 : cmp > 0;
    });
    return result;
}

}  // namespace je
