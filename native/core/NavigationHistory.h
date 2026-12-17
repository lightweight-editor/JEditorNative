#pragma once

#include <QList>
#include <QString>

#include <optional>

namespace je {

/// 瀏覽歷程的一個位置，行與欄從 0 起算 / A place in the navigation history; line and column are 0-based.
struct NavigationPoint {
    QString path;
    int line = 0;
    int column = 0;
};

/// 像 PyCharm 的 Back / Forward：跳轉前記下位置，同一檔案相近的位置合併成一筆。
/// Back and Forward as in PyCharm: the place before a jump is recorded, and nearby places in the same
/// file are merged into one entry so small cursor moves do not flood the history.
class NavigationHistory {
public:
    static constexpr int kLimit = 100;
    static constexpr int kNearLines = 10;

    /// 記下跳轉前的位置；之後的 Forward 紀錄會被清掉 / Record the place before a jump; clears Forward.
    void record(const NavigationPoint& point);

    /// 回到上一個位置；current 會放進 Forward / Go back; current goes onto the Forward stack.
    std::optional<NavigationPoint> back(const NavigationPoint& current);
    std::optional<NavigationPoint> forward(const NavigationPoint& current);

    bool canGoBack() const { return !back_.isEmpty(); }
    bool canGoForward() const { return !forward_.isEmpty(); }

    /// 檔案改名或刪除後，更新或移除它的紀錄 / Follow a renamed file, or drop a deleted one (newPath empty).
    void renamePath(const QString& oldPath, const QString& newPath);

private:
    static bool isNear(const NavigationPoint& left, const NavigationPoint& right);
    static void push(QList<NavigationPoint>& stack, const NavigationPoint& point);

    QList<NavigationPoint> back_;
    QList<NavigationPoint> forward_;
};

}  // namespace je
