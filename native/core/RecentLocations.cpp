#include "core/RecentLocations.h"

#include "core/LspTypes.h"

#include <cstdlib>

namespace je {

namespace {

bool isNear(const NavigationPoint& left, const NavigationPoint& right, int lines) {
    return pathKey(left.path) == pathKey(right.path) && std::abs(left.line - right.line) < lines;
}

}  // namespace

void RecentLocations::record(const NavigationPoint& point, bool edited) {
    if (point.path.isEmpty()) {
        return;
    }
    bool wasEdited = edited;
    for (qsizetype i = 0; i < locations_.size(); ++i) {
        if (isNear(locations_[i].point, point, kNearLines)) {
            wasEdited = wasEdited || locations_[i].edited;
            locations_.removeAt(i);
            break;
        }
    }
    locations_.prepend({point, wasEdited});
    while (locations_.size() > kLimit) {
        locations_.removeLast();
    }
    // 新的編輯讓「上一次編輯」重新從最新的算起 / A new edit restarts Last Edit Location from the newest.
    if (edited) {
        editCursor_ = -1;
    }
}

std::optional<NavigationPoint> RecentLocations::previousEdit(const NavigationPoint& current) {
    for (qsizetype i = editCursor_ + 1; i < locations_.size(); ++i) {
        if (!locations_[i].edited) {
            continue;
        }
        // 已經就在那次編輯的位置上就再往前一筆 / Already at that edit: go one further back.
        if (isNear(locations_[i].point, current, 1) && i + 1 < locations_.size()) {
            continue;
        }
        editCursor_ = static_cast<int>(i);
        return locations_[i].point;
    }
    return std::nullopt;
}

void RecentLocations::renamePath(const QString& oldPath, const QString& newPath) {
    const QString oldKey = pathKey(oldPath);
    for (qsizetype i = locations_.size() - 1; i >= 0; --i) {
        const QString key = pathKey(locations_[i].point.path);
        if (key != oldKey && !key.startsWith(oldKey + u'/')) {
            continue;
        }
        if (newPath.isEmpty()) {
            locations_.removeAt(i);
        } else {
            locations_[i].point.path = newPath + locations_[i].point.path.mid(oldPath.size());
        }
    }
}

}  // namespace je
