#include "ui/AdaptiveStyle.h"

#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QListView>
#include <QTreeView>

#include <QPainter>
#include <QStyleOptionTab>
#include <QTabBar>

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
constexpr double kControlHeight = 1.65;
constexpr double kDocumentTabSpace = 0.8;
constexpr double kDockTitleMargin = 0.35;

// 由目前控制項的調色盤判斷，切換主題時無須重建樣式。
// Use the widget palette so a live theme change needs no style replacement.
bool feather(const QStyleOption* option) {
    return option && option->palette.color(QPalette::Link) == QColor::fromRgb(ThemeManager::kFeatherAccent);
}

void rounded(QPainter* painter, const QRect& rect, const QColor& fill, const QColor& edge, qreal radius) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(fill);
    painter->setPen(edge);
    painter->drawRoundedRect(QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    painter->restore();
}

void drawClose(const QStyleOption& option, QPainter* painter) {
    const bool hover = option.state.testFlag(QStyle::State_MouseOver);
    if (hover) {
        rounded(painter, option.rect, option.palette.button().color(), Qt::transparent, option.rect.width() / 4.0);
    }
    const int inset = option.rect.width() / 4;
    const QRect cross = option.rect.adjusted(inset, inset, -inset, -inset);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(option.palette.color(hover ? QPalette::Text : QPalette::PlaceholderText), 1.5, Qt::SolidLine, Qt::RoundCap));
    painter->drawLine(cross.topLeft(), cross.bottomRight());
    painter->drawLine(cross.topRight(), cross.bottomLeft());
    painter->restore();
}

}  // namespace

AdaptiveStyle::AdaptiveStyle(QStyle* base) : QProxyStyle(base), unit_(uiUnit()) {}

QSize AdaptiveStyle::sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& contents,
                                      const QWidget* widget) const {
    QSize size = QProxyStyle::sizeFromContents(type, option, contents, widget);
    if (!feather(option)) {
        return size;
    }
    switch (type) {
    case CT_ItemViewItem:
        if (qobject_cast<const QTreeView*>(widget) || qobject_cast<const QListView*>(widget)) {
            size.rheight() += unit_ / 3;
        }
        break;
    case CT_MenuItem:
    case CT_MenuBarItem:
        size += QSize(unit_ / 2, unit_ / 4);
        break;
    case CT_LineEdit:
    case CT_ComboBox:
    case CT_PushButton:
    case CT_ToolButton:
        size.rheight() = std::max(size.height(), qRound(unit_ * kControlHeight));
        break;
    case CT_TabBarTab:
        size += QSize(unit_ / 3, unit_ / 5);
        break;
    default:
        break;
    }
    return size;
}

void AdaptiveStyle::drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                                  const QWidget* widget) const {
    if (!feather(option)) {
        QProxyStyle::drawPrimitive(element, option, painter, widget);
        return;
    }
    const auto& palette = option->palette;
    const bool down = option->state.testAnyFlags(State_On | State_Sunken);
    const bool focus = option->state.testFlag(State_HasFocus);
    const bool hover = option->state.testFlag(State_MouseOver);
    const qreal radius = unit_ / 3.0;
    switch (element) {
    case PE_PanelButtonCommand:
    case PE_PanelButtonTool: {
        const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option);
        const bool flat = (button && button->features.testFlag(QStyleOptionButton::Flat)) || option->state.testFlag(State_AutoRaise);
        if (flat && !down && !hover && !focus) {
            return;
        }
        const auto fill = down ? palette.highlight() : hover ? palette.mid() : palette.button();
        rounded(painter, option->rect, fill.color(), focus ? palette.link().color() : palette.mid().color(), radius);
        return;
    }
    case PE_PanelLineEdit:
        if (const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option); frame && frame->lineWidth > 0) {
            rounded(painter, option->rect, palette.base().color(), focus ? palette.link().color() : palette.mid().color(), radius);
            return;
        }
        break;
    case PE_IndicatorTabClose:
        drawClose(*option, painter);
        return;
    case PE_FrameStatusBarItem:
        return;
    case PE_PanelStatusBar:
        painter->fillRect(option->rect, palette.window());
        return;
    default:
        break;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

void AdaptiveStyle::drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                                const QWidget* widget) const {
    if (feather(option)) {
        if (element == CE_ToolBar) {
            painter->fillRect(option->rect, option->palette.window());
            return;
        }
        if (element == CE_ScrollBarSlider) {
            const bool vertical = option->rect.height() > option->rect.width();
            const int inset = std::max(1, unit_ / 6);
            const QRect thumb = vertical ? option->rect.adjusted(inset, 0, -inset, 0)
                                         : option->rect.adjusted(0, inset, 0, -inset);
            const auto role = option->state.testFlag(State_MouseOver) ? QPalette::PlaceholderText : QPalette::Light;
            rounded(painter, thumb, option->palette.color(role), Qt::transparent, unit_ / 4.0);
            return;
        }
    }
    const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option);
    if (element != CE_TabBarTabShape || !tab || !tab->documentMode || tab->shape != QTabBar::RoundedNorth) {
        QProxyStyle::drawControl(element, option, painter, widget);
        return;
    }
    const bool selected = tab->state.testFlag(State_Selected);
    const auto role = selected ? QPalette::Base : tab->state.testFlag(State_MouseOver) ? QPalette::AlternateBase
                                                                                       : QPalette::Window;
    if (feather(tab)) {
        const QRect shape = tab->rect.adjusted(1, 2, -1, -2);
        const QColor fill = selected ? tab->palette.highlight().color() : tab->palette.color(role);
        rounded(painter, shape, fill, Qt::transparent, unit_ / 3.0);
        if (selected) {
            const int margin = unit_ / 2;
            QRect line = shape.adjusted(margin, 0, -margin, 0);
            line.setTop(line.bottom() - std::max(1, unit_ / 10));
            painter->fillRect(line, tab->palette.link());
        }
        return;
    }
    painter->fillRect(tab->rect, tab->palette.brush(role));
    if (selected) {
        QRect line = tab->rect;
        line.setHeight(std::max(2, unit_ / 7));
        painter->fillRect(line, tab->palette.brush(QPalette::Link));
    }
}

int AdaptiveStyle::pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const {
    const auto size = [this](double ratio) { return std::max(kMinimumIcon, qRound(unit_ * ratio)); };
    switch (metric) {
    case PM_TabBarTabVSpace:
        if (const auto* bar = qobject_cast<const QTabBar*>(widget); bar && bar->documentMode()) {
            return qRound(unit_ * kDocumentTabSpace);
        }
        break;
    case PM_DockWidgetTitleMargin:
        return qRound(unit_ * kDockTitleMargin);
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
        break;
    }
    return QProxyStyle::pixelMetric(metric, option, widget);
}

}  // namespace je
