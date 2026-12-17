#include "ui/AdaptiveStyle.h"

#include "ui/UiMetrics.h"

namespace je {

namespace {

// 各種尺寸相對於字型行高的比例 / Each size as a ratio of the font's line height.
constexpr double kSmallIcon = 1.0;
constexpr double kToolBarIcon = 1.35;
constexpr double kLargeIcon = 2.0;
constexpr double kIndicator = 0.85;
constexpr double kScrollBar = 0.75;
constexpr double kTabClose = 0.8;
constexpr int kMinimumIcon = 16;

}  // namespace

AdaptiveStyle::AdaptiveStyle(QStyle* base) : QProxyStyle(base), unit_(uiUnit()) {}

int AdaptiveStyle::pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const {
    const auto size = [this](double ratio) { return std::max(kMinimumIcon, qRound(unit_ * ratio)); };
    switch (metric) {
    case PM_SmallIconSize:
    case PM_ListViewIconSize:
    case PM_TabBarIconSize:
    case PM_ButtonIconSize:
        return size(kSmallIcon);
    case PM_ToolBarIconSize:
        return size(kToolBarIcon);
    case PM_LargeIconSize:
    case PM_IconViewIconSize:
        return size(kLargeIcon);
    case PM_IndicatorWidth:
    case PM_IndicatorHeight:
    case PM_ExclusiveIndicatorWidth:
    case PM_ExclusiveIndicatorHeight:
        return std::max(QProxyStyle::pixelMetric(metric, option, widget), qRound(unit_ * kIndicator));
    case PM_ScrollBarExtent:
        return std::max(QProxyStyle::pixelMetric(metric, option, widget), qRound(unit_ * kScrollBar));
    case PM_TabCloseIndicatorWidth:
    case PM_TabCloseIndicatorHeight:
        return std::max(QProxyStyle::pixelMetric(metric, option, widget), qRound(unit_ * kTabClose));
    default:
        return QProxyStyle::pixelMetric(metric, option, widget);
    }
}

}  // namespace je
