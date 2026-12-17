#pragma once

#include "core/NavigationHistory.h"

#include <QList>
#include <QString>

#include <optional>

namespace je {

/// 一個最近位置：瀏覽到的地方或改過的地方 / A recent place: somewhere visited or edited.
struct RecentLocation {
    NavigationPoint point;
    bool edited = false;
};

/// PyCharm 的 Recent Locations（Ctrl+Shift+E）與 Last Edit Location（Ctrl+Shift+Backspace）：
/// 同一檔案相近的位置合併成一筆，最新的在前。
/// PyCharm's Recent Locations (Ctrl+Shift+E) and Last Edit Location (Ctrl+Shift+Backspace): nearby
/// places in one file merge into one entry, newest first.
class RecentLocations {
public:
    static constexpr int kLimit = 50;
    static constexpr int kNearLines = 5;

    void record(const NavigationPoint& point, bool edited);
    const QList<RecentLocation>& locations() const { return locations_; }

    /// 從 current 之前的那次編輯開始，一次往回一筆（連按時往更早的編輯走）。
    /// The edit before current, going one further back each time it is asked again.
    std::optional<NavigationPoint> previousEdit(const NavigationPoint& current);

    /// 檔案改名或刪除後跟著更新 / Follow a renamed file, or drop a deleted one (newPath empty).
    void renamePath(const QString& oldPath, const QString& newPath);

private:
    QList<RecentLocation> locations_;
    int editCursor_ = -1;
};

}  // namespace je
