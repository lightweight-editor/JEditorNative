#include "ui/AdaptiveStyle.h"

#include "ui/FlatPainter.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"
#include "ui/WindowChrome.h"

#include <QAbstractItemView>
#include <QFrame>
#include <QListView>
#include <QMainWindow>
#include <QMenu>
#include <QPainter>
#include <QStyleOption>
#include <QTabBar>
#include <QTreeView>

#include <algorithm>

namespace je {

namespace {

// 各種尺寸相對於字型行高的比例 / Each size as a ratio of the font's line height.
constexpr int kFieldFrame = 5;
constexpr double kSmallIcon = 1.0;
constexpr double kToolBarIcon = 1.2;
constexpr double kLargeIcon = 2.0;
constexpr double kIndicator = 0.85;
constexpr double kScrollBar = 0.75;
constexpr double kTabClose = 0.9;
constexpr int kMinimumIcon = 16;
constexpr double kControlHeight = 1.65;
constexpr double kDocumentTabSpace = 0.8;
constexpr double kDockTitleMargin = 0.35;
constexpr double kFieldPadding = 0.3;
constexpr double kButtonPadding = 0.9;
constexpr double kArrowColumn = 1.35;
// 底層畫下拉選單的文字時左右各再內縮一點，要一起算進寬度才不會切字 / The base insets a combo box's text a little more on
// both sides; without counting it, the last letter is cut.
constexpr double kComboSlack = 0.4;
constexpr double kRowPadding = 0.4;
constexpr double kSplitter = 0.35;
constexpr double kPanelGap = 0.4;
constexpr double kSliderHandle = 0.9;

const QStyleOptionSlider* sliderOption(const QStyleOptionComplex* option) {
    return qstyleoption_cast<const QStyleOptionSlider*>(option);
}

bool isRowView(const QWidget* widget) {
    return qobject_cast<const QTreeView*>(widget) != nullptr || qobject_cast<const QListView*>(widget) != nullptr;
}

/// 清單的下拉選單與數字欄：右側一欄放箭頭 / Combo and spin boxes keep a column for their arrows on the right.
QRect arrowColumn(const QRect& rect, int unit, Qt::LayoutDirection direction) {
    const int width = qRound(unit * kArrowColumn);
    return QStyle::visualRect(direction, rect, QRect(rect.right() + 1 - width, rect.top(), width, rect.height()));
}

QRect editColumn(const QRect& rect, int unit, Qt::LayoutDirection direction, bool arrows) {
    const int padding = qRound(unit * kFieldPadding);
    const int right = arrows ? qRound(unit * kArrowColumn) : padding;
    return QStyle::visualRect(direction, rect, rect.adjusted(padding, 1, -right, -1));
}

QRect spinPart(const QStyleOptionSpinBox& option, QStyle::SubControl part, int unit) {
    const bool buttons = option.buttonSymbols != QAbstractSpinBox::NoButtons;
    const QRect column = arrowColumn(option.rect, unit, option.direction).adjusted(1, 2, -2, -2);
    switch (part) {
    case QStyle::SC_SpinBoxUp: return buttons ? QRect(column.topLeft(), QSize(column.width(), column.height() / 2)) : QRect();
    case QStyle::SC_SpinBoxDown:
        return buttons ? QRect(column.left(), column.top() + column.height() / 2, column.width(), column.height() - column.height() / 2) : QRect();
    case QStyle::SC_SpinBoxEditField: return editColumn(option.rect, unit, option.direction, buttons);
    default: return option.rect;
    }
}

}  // namespace

AdaptiveStyle::AdaptiveStyle(QStyle* base)
    : QProxyStyle(base), unit_(uiUnit()), flat_(base != nullptr && base->name().compare(QLatin1StringView("fusion"), Qt::CaseInsensitive) == 0) {}

void AdaptiveStyle::polish(QWidget* widget) {
    QProxyStyle::polish(widget);
    if (!flat_) {
        return;
    }
    if (auto* view = qobject_cast<QAbstractItemView*>(widget)) {
        // 滑過的列要跟著變色 / The row under the mouse lights up.
        view->viewport()->setAttribute(Qt::WA_Hover);
    }
    if (qobject_cast<QMenu*>(widget) != nullptr || widget->inherits("QComboBoxPrivateContainer") || widget->inherits("QTipLabel")) {
        chrome::roundPopup(widget);
    }
}

QSize AdaptiveStyle::sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& contents,
                                      const QWidget* widget) const {
    const QSize size = QProxyStyle::sizeFromContents(type, option, contents, widget);
    return flat_ && option != nullptr ? flatSize(type, option, contents, size, widget) : size;
}

QSize AdaptiveStyle::flatSize(ContentsType type, const QStyleOption* option, const QSize& contents, const QSize& base,
                              const QWidget* widget) const {
    QSize size = base;
    const int height = qRound(unit_ * kControlHeight);
    switch (type) {
    case CT_ItemViewItem:
        if (isRowView(widget)) {
            size.rheight() += qRound(unit_ * kRowPadding);
        }
        break;
    case CT_MenuItem:
        if (const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option)) {
            return flat::menuItemSize(*item, contents, unit_);
        }
        break;
    case CT_MenuBarItem:
        size = contents + QSize(unit_, unit_ / 2);
        break;
    case CT_LineEdit:
        size = contents + QSize(2 * qRound(unit_ * kFieldPadding), 0);
        size.setHeight(std::max(size.height(), height));
        break;
    case CT_ComboBox:
    case CT_SpinBox:
        size.setWidth(std::max(size.width(), contents.width() + qRound(unit_ * (kArrowColumn + kFieldPadding + kComboSlack))));
        size.setHeight(std::max(size.height(), height));
        break;
    case CT_PushButton:
        size.setWidth(std::max(size.width(), contents.width() + 2 * qRound(unit_ * kButtonPadding)));
        size.setHeight(std::max(size.height(), height));
        break;
    case CT_ToolButton: {
        size.setHeight(std::max(size.height(), height));
        const auto* button = qstyleoption_cast<const QStyleOptionToolButton*>(option);
        if (button != nullptr && button->toolButtonStyle != Qt::ToolButtonIconOnly && !button->text.isEmpty()) {
            // 底層已經留了兩個空白的寬度，有箭頭時不再多留 / The base already leaves two spaces, so an arrow needs little more.
            size.rwidth() += flat::showsMenuArrow(*button) ? flat::menuArrowWidth(unit_) + unit_ / 8 : unit_ / 2;
        }
        // 只有圖示的按鈕做成正方形 / Icon-only buttons are square.
        size.setWidth(std::max(size.width(), size.height()));
        break;
    }
    case CT_TabBarTab:
        size += QSize(unit_ / 2, unit_ / 4);
        break;
    case CT_HeaderSection:
        size.rheight() += unit_ / 4;
        break;
    default:
        break;
    }
    return size;
}

void AdaptiveStyle::drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                                  const QWidget* widget) const {
    if (!flat_ || option == nullptr || !flat::drawPrimitive(element, *option, painter, widget, unit_)) {
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
}

void AdaptiveStyle::drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                                const QWidget* widget) const {
    if (flat_ && option != nullptr) {
        if (!drawFlatControl(element, option, painter, widget)) {
            QProxyStyle::drawControl(element, option, painter, widget);
        }
        return;
    }
    const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option);
    if (element != CE_TabBarTabShape || !tab || !tab->documentMode || tab->shape != QTabBar::RoundedNorth) {
        QProxyStyle::drawControl(element, option, painter, widget);
        return;
    }
    const bool selected = tab->state.testFlag(State_Selected);
    const auto role = selected ? QPalette::Base : tab->state.testFlag(State_MouseOver) ? QPalette::AlternateBase
                                                                                       : QPalette::Window;
    painter->fillRect(tab->rect, tab->palette.brush(role));
    if (selected) {
        QRect line = tab->rect;
        line.setHeight(std::max(2, unit_ / 7));
        painter->fillRect(line, tab->palette.brush(QPalette::Link));
    }
}

bool AdaptiveStyle::drawFlatLabel(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const {
    const Theme& theme = currentTheme();
    if (element == CE_PushButtonLabel) {
        if (const auto* button = qstyleoption_cast<const QStyleOptionButton*>(option);
            button != nullptr && button->features.testFlag(QStyleOptionButton::DefaultButton) && button->state.testFlag(State_Enabled)) {
            QStyleOptionButton copy(*button);
            copy.palette.setColor(QPalette::ButtonText, theme.accentText);
            QProxyStyle::drawControl(element, &copy, painter, widget);
            return true;
        }
        return false;
    }
    // 沒選到的分頁用次要文字色；分頁自己指定的顏色（例如版本控制狀態）保留
    // Unselected tabs use the muted colour; a colour set on the tab itself, such as VCS status, stays.
    if (const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option);
        tab != nullptr && !tab->state.testFlag(State_Selected) && tab->palette.color(QPalette::WindowText) == theme.foreground) {
        QStyleOptionTab copy(*tab);
        copy.palette.setColor(QPalette::WindowText, theme.mutedForeground);
        QProxyStyle::drawControl(element, &copy, painter, widget);
        return true;
    }
    return false;
}

bool AdaptiveStyle::drawFlatControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const {
    const Theme& theme = currentTheme();
    const bool mnemonics = proxy()->styleHint(SH_UnderlineShortcut, option, widget) != 0;
    switch (element) {
    case CE_ToolBar:
        // 面板裡的工具列不塗底，跟著面板的底色 / A tool bar inside a panel keeps the panel's own background.
        if (widget != nullptr && qobject_cast<const QMainWindow*>(widget->parentWidget()) == nullptr) {
            return true;
        }
        painter->fillRect(option->rect, theme.windowBackground);
        return true;
    case CE_ShapedFrame:
        if (const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option);
            frame != nullptr && (frame->frameShape == QFrame::HLine || frame->frameShape == QFrame::VLine)) {
            const bool flatLine = frame->frameShape == QFrame::HLine;
            const QPoint centre = option->rect.center();
            painter->fillRect(flatLine ? QRect(option->rect.left(), centre.y(), option->rect.width(), 1)
                                       : QRect(centre.x(), option->rect.top(), 1, option->rect.height()), theme.border);
            return true;
        }
        return false;
    case CE_MenuBarEmptyArea:
        painter->fillRect(option->rect, theme.windowBackground);
        return true;
    case CE_MenuEmptyArea:
        painter->fillRect(option->rect, theme.raised);
        return true;
    case CE_SizeGrip:
        return true;
    case CE_Splitter:
        if (option->state.testFlag(State_MouseOver)) {
            flat::drawPrimitive(PE_IndicatorDockWidgetResizeHandle, *option, painter, widget, unit_);
        }
        return true;
    case CE_MenuItem:
        if (const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option)) {
            flat::drawMenuItem(*item, painter, mnemonics, unit_);
        }
        return true;
    case CE_MenuBarItem:
        if (const auto* item = qstyleoption_cast<const QStyleOptionMenuItem*>(option)) {
            flat::drawMenuBarItem(*item, painter, mnemonics, unit_);
        }
        return true;
    case CE_HeaderSection:
        if (const auto* header = qstyleoption_cast<const QStyleOptionHeader*>(option)) {
            flat::drawHeader(*header, painter);
        }
        return true;
    case CE_HeaderEmptyArea:
        painter->fillRect(option->rect, option->palette.base());
        painter->fillRect(QRect(option->rect.left(), option->rect.bottom(), option->rect.width(), 1), theme.border);
        return true;
    case CE_ProgressBarGroove:
        flat::roundedRect(painter, option->rect, theme.pressed, Qt::transparent, unit_ / 3.5);
        return true;
    case CE_ProgressBarContents:
        // 不定長度的動畫交回 Fusion / The animation of an indeterminate bar stays with Fusion.
        if (const auto* bar = qstyleoption_cast<const QStyleOptionProgressBar*>(option); bar != nullptr && bar->maximum > bar->minimum) {
            flat::drawProgress(*bar, painter, unit_);
            return true;
        }
        return false;
    case CE_TabBarTabShape:
        if (const auto* tab = qstyleoption_cast<const QStyleOptionTab*>(option);
            tab != nullptr && (tab->shape == QTabBar::RoundedNorth || tab->shape == QTabBar::TriangularNorth)) {
            flat::drawTab(*tab, painter, unit_);
            return true;
        }
        return false;
    case CE_PushButtonLabel:
    case CE_TabBarTabLabel:
        return drawFlatLabel(element, option, painter, widget);
    default:
        return false;
    }
}

void AdaptiveStyle::drawComplexControl(ComplexControl control, const QStyleOptionComplex* option, QPainter* painter,
                                       const QWidget* widget) const {
    const auto rect = [this, control, option, widget](SubControl part) { return proxy()->subControlRect(control, option, part, widget); };
    if (flat_ && option != nullptr) {
        if (const auto* bar = sliderOption(option); bar != nullptr && control == CC_ScrollBar) {
            flat::drawScrollBar(*bar, painter, rect(SC_ScrollBarSlider), unit_);
            return;
        }
        if (const auto* slider = sliderOption(option); slider != nullptr && control == CC_Slider && slider->tickPosition == QSlider::NoTicks) {
            flat::drawSlider(*slider, painter, rect(SC_SliderHandle), unit_);
            return;
        }
        if (const auto* combo = qstyleoption_cast<const QStyleOptionComboBox*>(option)) {
            flat::drawComboBox(*combo, painter, rect(SC_ComboBoxArrow), unit_);
            return;
        }
        if (const auto* spin = qstyleoption_cast<const QStyleOptionSpinBox*>(option)) {
            flat::drawSpinBox(*spin, painter, rect(SC_SpinBoxUp), rect(SC_SpinBoxDown), unit_);
            return;
        }
        if (const auto* group = qstyleoption_cast<const QStyleOptionGroupBox*>(option)) {
            flat::drawGroupBox(*group, painter, rect(SC_GroupBoxLabel), unit_);
            if (group->subControls.testFlag(SC_GroupBoxCheckBox)) {
                QStyleOption box(*group);
                box.rect = rect(SC_GroupBoxCheckBox);
                flat::drawPrimitive(PE_IndicatorCheckBox, box, painter, widget, unit_);
            }
            return;
        }
        if (control == CC_ToolButton) {
            drawToolButton(option, painter, widget);
            return;
        }
    }
    QProxyStyle::drawComplexControl(control, option, painter, widget);
}

void AdaptiveStyle::setFramed(QFrame* field) {
    field->setProperty(kFramed, true);
    // 外框寬度在建構時就算好了，重設形狀才會依新的屬性再算 / The frame width was computed on construction; setting the shape again
    // makes the new property count.
    field->setFrameShape(QFrame::StyledPanel);
}

void AdaptiveStyle::drawToolButton(const QStyleOptionComplex* option, QPainter* painter, const QWidget* widget) const {
    const auto* button = qstyleoption_cast<const QStyleOptionToolButton*>(option);
    if (button == nullptr || button->features.testFlag(QStyleOptionToolButton::MenuButtonPopup)) {
        // 分成兩半的按鈕（主動作與選單）維持底層的畫法 / A split button keeps the base painting.
        QProxyStyle::drawComplexControl(CC_ToolButton, option, painter, widget);
        return;
    }
    QStyleOptionToolButton copy(*button);
    copy.features &= ~QStyleOptionToolButton::ToolButtonFeatures(QStyleOptionToolButton::HasMenu);
    proxy()->drawPrimitive(PE_PanelButtonTool, &copy, painter, widget);
    if (flat::showsMenuArrow(*button)) {
        const int width = flat::menuArrowWidth(unit_);
        const QRect arrow(copy.rect.right() + 1 - width - unit_ / 5, copy.rect.top(), width, copy.rect.height());
        flat::chevron(painter, visualRect(copy.direction, copy.rect, arrow), Qt::DownArrow, currentTheme().mutedForeground, unit_);
        copy.rect = visualRect(copy.direction, copy.rect, copy.rect.adjusted(unit_ / 8, 0, -width - unit_ / 8, 0));
    }
    proxy()->drawControl(CE_ToolButtonLabel, &copy, painter, widget);
}

QRect AdaptiveStyle::subElementRect(SubElement element, const QStyleOption* option, const QWidget* widget) const {
    const QRect base = QProxyStyle::subElementRect(element, option, widget);
    if (!flat_ || element != SE_LineEditContents) {
        return base;
    }
    const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(option);
    const int padding = frame != nullptr && frame->lineWidth > 0 ? qRound(unit_ * kFieldPadding) : 0;
    return padding > 0 ? option->rect.adjusted(padding, 1, -padding, -1) : base;
}

QRect AdaptiveStyle::subControlRect(ComplexControl control, const QStyleOptionComplex* option, SubControl part,
                                    const QWidget* widget) const {
    if (flat_ && option != nullptr) {
        if (const auto* bar = sliderOption(option); bar != nullptr && control == CC_ScrollBar) {
            return visualRect(bar->direction, bar->rect, flat::scrollBarRect(*bar, part, unit_));
        }
        if (control == CC_ComboBox && part == SC_ComboBoxArrow) {
            return arrowColumn(option->rect, unit_, option->direction);
        }
        if (control == CC_ComboBox && part == SC_ComboBoxEditField) {
            return editColumn(option->rect, unit_, option->direction, true);
        }
        if (const auto* spin = qstyleoption_cast<const QStyleOptionSpinBox*>(option)) {
            return spinPart(*spin, part, unit_);
        }
    }
    return QProxyStyle::subControlRect(control, option, part, widget);
}

int AdaptiveStyle::styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* result) const {
    if (flat_) {
        switch (hint) {
        case SH_ComboBox_Popup:                  // 清單開在下拉選單下面，不蓋住它 / The list opens below the box instead of over it.
        case SH_DialogButtonBox_ButtonsHaveIcons:
        case SH_EtchDisabledText:
        case SH_DockWidget_ButtonsHaveFrame:
            return 0;
        case SH_ItemView_ShowDecorationSelected:
            return 1;
        case SH_ToolTipLabel_Opacity:
            return 255;
        default:
            break;
        }
    }
    return QProxyStyle::styleHint(hint, option, widget, result);
}

int AdaptiveStyle::flatMetric(PixelMetric metric, const QWidget* widget) const {
    constexpr int kUnchanged = -1;
    switch (metric) {
    case PM_MenuPanelWidth: return 1;
    case PM_MenuHMargin:
    case PM_MenuVMargin: return unit_ / 4;
    case PM_MenuBarPanelWidth: return 0;
    case PM_MenuBarItemSpacing: return 0;
    case PM_ScrollBarExtent: return qRound(unit_ * kScrollBar);
    case PM_ScrollBarSliderMin: return unit_;
    case PM_SplitterWidth: return qRound(unit_ * kSplitter);
    case PM_DockWidgetSeparatorExtent: return qRound(unit_ * kPanelGap);
    case PM_ToolBarFrameWidth: return 0;
    case PM_ToolBarItemSpacing: return unit_ / 8;
    case PM_ToolBarItemMargin: return unit_ / 5;
    case PM_ToolBarHandleExtent: return 0;
    case PM_ToolBarSeparatorExtent: return unit_ / 2;
    case PM_SliderThickness:
    case PM_SliderControlThickness:
    case PM_SliderLength: return qRound(unit_ * kSliderHandle);
    case PM_TabBarBaseOverlap:
    case PM_TabBarTabShiftVertical:
    case PM_TabBarTabShiftHorizontal: return 0;
    case PM_ButtonShiftHorizontal:
    case PM_ButtonShiftVertical: return 0;
    case PM_DefaultFrameWidth:
        if (widget != nullptr && widget->property(kFramed).toBool()) {
            return std::max(2, unit_ / kFieldFrame);
        }
        return flat::isFrameless(widget) && qobject_cast<const QAbstractScrollArea*>(widget) != nullptr ? 0 : kUnchanged;
    default: return kUnchanged;
    }
}

int AdaptiveStyle::pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const {
    if (metric == PM_MenuBarVMargin && widget != nullptr) {
        if (const QVariant margin = widget->property(kMenuBarMargin); margin.isValid()) {
            return margin.toInt();
        }
    }
    if (flat_) {
        if (const int value = flatMetric(metric, widget); value >= 0) {
            return value;
        }
    }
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
