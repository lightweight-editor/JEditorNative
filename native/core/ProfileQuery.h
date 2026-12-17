#pragma once

#include "core/Profiler.h"

namespace je {

enum class ProfileColumn { Name, Calls, Self, Total, Source, Count };

struct ProfileQuery {
    enum class Scope { Functions, Callers, Callees };
    Scope scope = Scope::Functions;
    int focus = -1;
    QString filter;
    bool projectOnly = false;
    ProfileColumn column = ProfileColumn::Self;
    Qt::SortOrder order = Qt::DescendingOrder;
};

struct ProfileRow {
    int function;
    ProfileTiming timing;
    QString source;
};

struct ProfileSelection {
    QList<ProfileRow> rows;
    QList<int> hotspots;
};

/// 主表用函式統計，呼叫者和被呼叫者表只顯示該邊的統計。
/// Main rows show totals. Caller and callee rows show metrics for that specific edge.
ProfileSelection queryProfile(const ProfileReport& report, const ProfileQuery& query, const std::atomic_bool& cancel);

}  // namespace je
