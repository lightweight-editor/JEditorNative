#include "ui/FlatPainter.h"

#include "ui/AdaptiveStyle.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QAbstractItemView>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QDockWidget>
#include <QListView>
#include <QMainWindow>
#include <QPainter>
#include <QPushButton>
#include <QStyleOption>
#include <QTabBar>
#include <QTabWidget>
#include <QTreeView>

#include <algorithm>

namespace je::flat {

namespace {

constexpr qreal kLineWidth = 1.0;
constexpr qreal kFocusWidth = 1.5;
constexpr qreal kDisabledOpacity = 0.45;
constexpr qreal kIdleCloseOpacity = 0.6;
constexpr qreal kChevronShare = 0.5;
constexpr qreal kChevronWidth = 1.4;
constexpr qreal kAccentHover = 0.14;
constexpr qreal kFieldEdge = 0.35;
constexpr qreal kToolHover = 0.09;
constexpr qreal kToolPressed = 0.16;
// 分頁底線的粗細 / The thickness of the line under a tab.
constexpr int kTabLineDivisor = 7;

QColor blend(const QColor& from, const QColor& to, qreal amount) {
    const auto mix = [amount](int a, int b) { return qRound(a + (b - a) * amount); };
    return QColor(mix(from.red(), to.red()), mix(from.green(), to.green()), mix(from.blue(), to.blue()));
}

QColor translucent(QColor color, qreal alpha) {
    color.setAlphaF(static_cast<float>(alpha));
    return color;
}

qreal radiusFor(int unit) {
    return unit / 3.5;
}

bool has(const QStyleOption& option, QStyle::StateFlag flag) {
    return option.state.testFlag(flag);
}

/// 停用的控制項整個變淡 / A disabled control fades as a whole.
class Faded {
public:
    Faded(QPainter* painter, bool faded) : painter_(painter) {
        painter_->save();
        if (faded) {
            painter_->setOpacity(painter_->opacity() * kDisabledOpacity);
        }
    }
    ~Faded() { painter_->restore(); }
    Q_DISABLE_COPY_MOVE(Faded)

private:
    QPainter* painter_;
};

void drawCheck(const QStyleOption& option, QPainter* painter, bool round) {
    const Theme& theme = currentTheme();
    const bool on = has(option, QStyle::State_On);
    const bool partial = has(option, QStyle::State_NoChange);
    const Faded faded(painter, !has(option, QStyle::State_Enabled));
    const qreal side = std::min(option.rect.width(), option.rect.height()) - 1;
    QRectF box(0, 0, side, side);
    box.moveCenter(QRectF(option.rect).center());
    const bool active = has(option, QStyle::State_MouseOver) || has(option, QStyle::State_HasFocus);
    const QColor edge = on || partial ? theme.accent : active ? theme.link : theme.outline;
    const QColor fill = on || partial ? theme.accent : theme.panelBackground;
    roundedRect(painter, box, fill, edge, round ? side / 2 : side / 4);
    painter->setRenderHint(QPainter::Antialiasing);
    if (partial) {
        painter->setPen(QPen(theme.accentText, side / 8, Qt::SolidLine, Qt::RoundCap));
        painter->drawLine(QPointF(box.left() + side / 4, box.center().y()), QPointF(box.right() - side / 4, box.center().y()));
    } else if (on && round) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(theme.accentText);
        painter->drawEllipse(box.center(), side / 5, side / 5);
    } else if (on) {
        paintIcon(painter, IconId::Check, box, theme.accentText);
    }
}

void drawClose(const QStyleOption& option, QPainter* painter, int unit) {
    const Theme& theme = currentTheme();
    const bool hover = has(option, QStyle::State_MouseOver) && has(option, QStyle::State_Enabled);
    if (hover) {
        roundedRect(painter, option.rect, translucent(theme.foreground, kToolPressed), Qt::transparent, radiusFor(unit));
    }
    painter->save();
    if (!hover && !has(option, QStyle::State_Selected)) {
        painter->setOpacity(kIdleCloseOpacity);
    }
    paintIcon(painter, IconId::Close, option.rect, hover ? theme.foreground : theme.mutedForeground);
    painter->restore();
}

void drawToolPanel(const QStyleOption& option, QPainter* painter, int unit) {
    const Theme& theme = currentTheme();
    const bool enabled = has(option, QStyle::State_Enabled);
    const bool on = has(option, QStyle::State_On);
    const bool down = has(option, QStyle::State_Sunken);
    const bool hover = has(option, QStyle::State_MouseOver) && enabled;
    const bool focus = has(option, QStyle::State_HasFocus) && has(option, QStyle::State_KeyboardFocusChange);
    // 沒有 AutoRaise 的工具按鈕自成一個按鈕，要看得出邊界 / A tool button without auto-raise is a button of its own.
    const bool boxed = !has(option, QStyle::State_AutoRaise);
    if (!on && !down && !hover && !focus && !boxed) {
        return;
    }
    QColor fill = boxed ? theme.control : QColor(Qt::transparent);
    if (on) {
        fill = theme.uiSelection;
    } else if (down) {
        fill = translucent(theme.foreground, kToolPressed);
    } else if (hover) {
        fill = boxed ? theme.controlHover : translucent(theme.foreground, kToolHover);
    }
    roundedRect(painter, option.rect, fill, focus ? theme.link : boxed ? theme.border : QColor(Qt::transparent), radiusFor(unit));
}

// 樹的一列可能分成縮排與儲存格兩次畫：每次都畫整列的圓角底色，只留自己的那一段，接起來沒有縫
// A tree row is painted in pieces, the indentation and the cell. Each piece paints the whole rounded row and
// keeps its own part, so they join without a seam.
void drawItemPanel(const QStyleOption& option, QPainter* painter, const QWidget* widget, int unit) {
    const Theme& theme = currentTheme();
    const auto* item = qstyleoption_cast<const QStyleOptionViewItem*>(&option);
    const bool selected = has(option, QStyle::State_Selected);
    const bool hover = has(option, QStyle::State_MouseOver) && has(option, QStyle::State_Enabled);
    if (item != nullptr && item->backgroundBrush.style() != Qt::NoBrush) {
        painter->fillRect(option.rect, item->backgroundBrush);
    }
    if (!selected && !hover) {
        return;
    }
    // 工具視窗沒有焦點時，選取改成中性色，看得出鍵盤現在作用在哪裡
    // Without the focus, a tool window's selection turns neutral, showing where the keyboard goes.
    const bool idle = widget != nullptr && isFrameless(widget) && !widget->hasFocus();
    const QColor fill = !selected ? theme.hover : idle ? theme.pressed : theme.uiSelection;
    QRect row = option.rect;
    const auto* tree = qobject_cast<const QTreeView*>(widget);
    if (tree != nullptr && tree->selectionBehavior() == QAbstractItemView::SelectRows) {
        row.setLeft(0);
        row.setRight(tree->viewport()->width() - 1);
    } else if (tree == nullptr && qobject_cast<const QListView*>(widget) == nullptr) {
        painter->fillRect(option.rect, fill);
        return;
    }
    painter->save();
    painter->setClipRect(option.rect, Qt::IntersectClip);
    const int inset = std::max(1, unit / 5);
    roundedRect(painter, row.adjusted(inset, 0, -inset, 0), fill, Qt::transparent, radiusFor(unit));
    painter->restore();
}

void drawBranch(const QStyleOption& option, QPainter* painter, int unit) {
    if (!has(option, QStyle::State_Children)) {
        return;
    }
    const Qt::ArrowType closed = option.direction == Qt::RightToLeft ? Qt::LeftArrow : Qt::RightArrow;
    chevron(painter, option.rect, has(option, QStyle::State_Open) ? Qt::DownArrow : closed, currentTheme().mutedForeground, unit);
}

void drawLineEditPanel(const QStyleOption& option, QPainter* painter, const QWidget* widget, int unit) {
    const auto* frame = qstyleoption_cast<const QStyleOptionFrame*>(&option);
    if (frame != nullptr && frame->lineWidth > 0) {
        drawField(option, painter, option.rect, unit);
        return;
    }
    // 下拉選單與數字欄裡的輸入欄由外層畫底色，圓角才不會被蓋掉
    // Inside a combo or spin box the outer control paints the background, so its corners stay round.
    const QWidget* parent = widget != nullptr ? widget->parentWidget() : nullptr;
    if (qobject_cast<const QComboBox*>(parent) == nullptr && qobject_cast<const QAbstractSpinBox*>(parent) == nullptr) {
        painter->fillRect(option.rect, option.palette.base());
    }
}

void drawFocus(const QStyleOption& option, QPainter* painter, const QWidget* widget, int unit) {
    // 按鈕在自己的外框顯示焦點，選取的列本身就看得出來 / Buttons show focus on their own edge; a selected row shows itself.
    if (qobject_cast<const QPushButton*>(widget) != nullptr || has(option, QStyle::State_Selected)) {
        return;
    }
    roundedRect(painter, option.rect, Qt::transparent, currentTheme().link, radiusFor(unit));
}

void drawResizeHandle(const QStyleOption& option, QPainter* painter, int unit) {
    if (!has(option, QStyle::State_MouseOver)) {
        return;
    }
    // 這個狀態旗標在分隔線上表示它兩側的排列方向 / On a separator this flag gives the direction its sides are laid out in.
    const bool horizontal = option.rect.width() > option.rect.height();
    const int thickness = std::max(2, unit / 8);
    QRect line = option.rect;
    if (horizontal) {
        line.setHeight(thickness);
    } else {
        line.setWidth(thickness);
    }
    line.moveCenter(option.rect.center());
    painter->fillRect(line, currentTheme().link);
}

bool drawArrow(QStyle::PrimitiveElement element, const QStyleOption& option, QPainter* painter, int unit) {
    const Theme& theme = currentTheme();
    const QColor color = has(option, QStyle::State_Enabled) ? theme.mutedForeground : theme.outline;
    switch (element) {
    case QStyle::PE_IndicatorArrowUp:
    case QStyle::PE_IndicatorSpinUp:
        chevron(painter, option.rect, Qt::UpArrow, color, unit);
        return true;
    case QStyle::PE_IndicatorArrowDown:
    case QStyle::PE_IndicatorSpinDown:
        chevron(painter, option.rect, Qt::DownArrow, color, unit);
        return true;
    case QStyle::PE_IndicatorArrowLeft:
        chevron(painter, option.rect, Qt::LeftArrow, color, unit);
        return true;
    case QStyle::PE_IndicatorArrowRight:
        chevron(painter, option.rect, Qt::RightArrow, color, unit);
        return true;
    case QStyle::PE_IndicatorHeaderArrow:
        if (const auto* header = qstyleoption_cast<const QStyleOptionHeader*>(&option)) {
            chevron(painter, option.rect, header->sortIndicator == QStyleOptionHeader::SortUp ? Qt::UpArrow : Qt::DownArrow, color, unit);
        }
        return true;
    default:
        return false;
    }
}

// QTabWidget 替角落的按鈕畫底線時多加了一次按鈕的位移，按鈕比分頁列矮時線會畫得太低；改用分頁列自己的底邊
// QTabWidget adds a corner button's own offset once too often when it draws the line under it, which lands too low when
// the button is shorter than the tab bar; the tab bar's own bottom edge is used instead.
int tabBarBaseLine(const QStyleOption& option, const QPainter* painter, const QWidget* widget) {
    const bool underCorner = qobject_cast<const QTabBar*>(widget) != nullptr && painter->device() != widget &&
                             qobject_cast<const QTabWidget*>(widget->parentWidget()) != nullptr;
    return underCorner ? widget->geometry().bottom() : option.rect.bottom();
}

bool drawPanel(QStyle::PrimitiveElement element, const QStyleOption& option, QPainter* painter, const QWidget* widget) {
    const Theme& theme = currentTheme();
    const auto edge = [&option, painter](const QColor& color) {
        painter->save();
        painter->setPen(color);
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(option.rect.adjusted(0, 0, -1, -1));
        painter->restore();
    };
    switch (element) {
    case QStyle::PE_Frame:
        if (widget != nullptr && widget->property(AdaptiveStyle::kFramed).toBool()) {
            // 和單行輸入框一樣的圓角與底色 / The rounded corners and fill of a one-line field.
            roundedRect(painter, option.rect, theme.panelBackground, blend(theme.border, theme.outline, kFieldEdge), radiusFor(uiUnit()));
        } else if (!isFrameless(widget)) {
            edge(theme.border);
        }
        return true;
    case QStyle::PE_PanelTipLabel:
    case QStyle::PE_PanelMenu:
        painter->fillRect(option.rect, theme.raised);
        if (element == QStyle::PE_PanelTipLabel) {
            edge(theme.border);
        }
        return true;
    case QStyle::PE_FrameMenu:
    case QStyle::PE_FrameDockWidget:
        edge(theme.border);
        return true;
    case QStyle::PE_FrameTabWidget:
        painter->fillRect(QRect(option.rect.topLeft(), QSize(option.rect.width(), 1)), theme.border);
        return true;
    case QStyle::PE_FrameTabBarBase:
        painter->fillRect(QRect(option.rect.left(), tabBarBaseLine(option, painter, widget), option.rect.width(), 1), theme.border);
        return true;
    case QStyle::PE_PanelStatusBar:
        painter->fillRect(option.rect, theme.windowBackground);
        return true;
    case QStyle::PE_PanelScrollAreaCorner:
        painter->fillRect(option.rect, option.palette.base());
        return true;
    case QStyle::PE_FrameStatusBarItem:
    case QStyle::PE_IndicatorToolBarHandle:
    case QStyle::PE_FrameLineEdit:
        return true;
    default:
        return false;
    }
}

}  // namespace

void roundedRect(QPainter* painter, const QRectF& rect, const QColor& fill, const QColor& edge, qreal radius) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(fill);
    if (edge.alpha() == 0) {
        painter->setPen(Qt::NoPen);
        painter->drawRoundedRect(rect, radius, radius);
    } else {
        painter->setPen(QPen(edge, kLineWidth));
        painter->drawRoundedRect(rect.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    }
    painter->restore();
}

void chevron(QPainter* painter, const QRectF& rect, Qt::ArrowType direction, const QColor& color, int unit) {
    const qreal half = std::min({unit * kChevronShare, rect.width(), rect.height()}) / 2;
    const qreal rise = half / 2;
    const QPointF c = rect.center();
    QPolygonF line;
    switch (direction) {
    case Qt::UpArrow: line = {c + QPointF(-half, rise), c + QPointF(0, -rise), c + QPointF(half, rise)}; break;
    case Qt::LeftArrow: line = {c + QPointF(rise, -half), c + QPointF(-rise, 0), c + QPointF(rise, half)}; break;
    case Qt::RightArrow: line = {c + QPointF(-rise, -half), c + QPointF(rise, 0), c + QPointF(-rise, half)}; break;
    default: line = {c + QPointF(-half, -rise), c + QPointF(0, rise), c + QPointF(half, -rise)}; break;
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(color, kChevronWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->drawPolyline(line);
    painter->restore();
}

bool isFrameless(const QWidget* widget) {
    if (widget == nullptr || widget->property(AdaptiveStyle::kFramed).toBool()) {
        return false;
    }
    const QWidget* window = widget->window();
    return qobject_cast<const QMainWindow*>(window) != nullptr || qobject_cast<const QDockWidget*>(window) != nullptr;
}

void drawButton(const QStyleOptionButton& option, QPainter* painter, int unit) {
    const Theme& theme = currentTheme();
    const bool enabled = has(option, QStyle::State_Enabled);
    const bool hover = has(option, QStyle::State_MouseOver) && enabled;
    const bool down = has(option, QStyle::State_Sunken);
    const bool primary = option.features.testFlag(QStyleOptionButton::DefaultButton) && enabled;
    const bool focus = has(option, QStyle::State_HasFocus) && has(option, QStyle::State_KeyboardFocusChange);
    if (option.features.testFlag(QStyleOptionButton::Flat) && !hover && !down && !focus && !has(option, QStyle::State_On)) {
        return;
    }
    QColor fill = theme.control;
    QColor edge = blend(theme.border, theme.outline, kFieldEdge);
    if (primary) {
        const QColor strong = theme.dark ? QColor(Qt::white) : QColor(Qt::black);
        fill = hover || down ? blend(theme.accent, strong, kAccentHover) : theme.accent;
        edge = fill;
    } else if (has(option, QStyle::State_On)) {
        fill = theme.uiSelection;
        edge = theme.link;
    } else if (down) {
        fill = theme.pressed;
    } else if (hover) {
        fill = theme.controlHover;
    }
    const Faded faded(painter, !enabled);
    roundedRect(painter, option.rect, fill, focus ? theme.link : edge, radiusFor(unit));
    if (focus && primary) {
        // 強調色的按鈕再描一圈內框，焦點才看得出來 / An accent button gets an inner ring, or its focus would not show.
        roundedRect(painter, QRectF(option.rect).adjusted(2, 2, -2, -2), Qt::transparent, theme.accentText, radiusFor(unit) - 1);
    }
}

void drawField(const QStyleOption& option, QPainter* painter, const QRect& rect, int unit) {
    const Theme& theme = currentTheme();
    const bool enabled = has(option, QStyle::State_Enabled);
    const bool focus = has(option, QStyle::State_HasFocus);
    const QColor idle = blend(theme.border, theme.outline, kFieldEdge);
    const QColor edge = focus ? theme.link : has(option, QStyle::State_MouseOver) && enabled ? theme.outline : idle;
    const Faded faded(painter, !enabled);
    const QColor fill = option.palette.color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::Base);
    roundedRect(painter, rect, fill, edge, radiusFor(unit));
}

void drawTab(const QStyleOptionTab& option, QPainter* painter, int unit) {
    const Theme& theme = currentTheme();
    const bool selected = has(option, QStyle::State_Selected);
    const int inset = std::max(1, unit / 8);
    if (!selected && has(option, QStyle::State_MouseOver)) {
        roundedRect(painter, option.rect.adjusted(inset, inset, -inset, -inset), translucent(theme.foreground, kToolHover),
                    Qt::transparent, radiusFor(unit));
    }
    if (!selected) {
        return;
    }
    const bool idle = option.state.testFlag(QStyle::State_Active);
    const int thickness = std::max(2, unit / kTabLineDivisor);
    const int margin = unit / 3;
    const QRectF line(option.rect.left() + margin, option.rect.bottom() + 1 - thickness, option.rect.width() - 2 * margin, thickness);
    roundedRect(painter, line, idle ? theme.link : theme.outline, Qt::transparent, thickness / 2.0);
}

void drawHeader(const QStyleOptionHeader& option, QPainter* painter) {
    const Theme& theme = currentTheme();
    painter->fillRect(option.rect, option.palette.base());
    painter->fillRect(QRect(option.rect.left(), option.rect.bottom(), option.rect.width(), 1), theme.border);
    if (option.orientation == Qt::Horizontal && option.position != QStyleOptionHeader::End
        && option.position != QStyleOptionHeader::OnlyOneSection) {
        const int gap = option.rect.height() / 4;
        painter->fillRect(QRect(option.rect.right(), option.rect.top() + gap, 1, option.rect.height() - 2 * gap), theme.border);
    }
}

void drawProgress(const QStyleOptionProgressBar& option, QPainter* painter, int unit) {
    const Theme& theme = currentTheme();
    const qreal span = static_cast<qreal>(option.maximum) - option.minimum;
    const qreal share = span > 0 ? std::clamp((option.progress - option.minimum) / span, 0.0, 1.0) : 0.0;
    QRectF bar = option.rect;
    bar.setWidth(bar.width() * share);
    if (option.direction == Qt::RightToLeft) {
        bar.moveRight(QRectF(option.rect).right());
    }
    // 進度很小時圓角矩形會變形，用裁切保持形狀 / At small values the rounded shape would distort, so it is clipped instead.
    painter->save();
    painter->setClipRect(bar);
    // 自己設了顏色的進度列用它的，例如快用完的額度 / A bar that was given its own colour keeps it, such as a limit that is almost used up.
    const auto* widget = qobject_cast<const QWidget*>(option.styleObject);
    const bool own = widget != nullptr && widget->testAttribute(Qt::WA_SetPalette);
    roundedRect(painter, option.rect, own ? option.palette.color(QPalette::Highlight) : option.textVisible ? theme.uiSelection : theme.accent, Qt::transparent, radiusFor(unit));
    painter->restore();
}

bool drawPrimitive(QStyle::PrimitiveElement element, const QStyleOption& option, QPainter* painter, const QWidget* widget, int unit) {
    switch (element) {
    case QStyle::PE_PanelButtonCommand:
        if (const auto* button = qstyleoption_cast<const QStyleOptionButton*>(&option)) {
            drawButton(*button, painter, unit);
            return true;
        }
        return false;
    case QStyle::PE_FrameDefaultButton: return true;
    case QStyle::PE_PanelButtonTool: drawToolPanel(option, painter, unit); return true;
    case QStyle::PE_IndicatorCheckBox:
    case QStyle::PE_IndicatorItemViewItemCheck: drawCheck(option, painter, false); return true;
    case QStyle::PE_IndicatorRadioButton: drawCheck(option, painter, true); return true;
    case QStyle::PE_PanelLineEdit: drawLineEditPanel(option, painter, widget, unit); return true;
    case QStyle::PE_FrameFocusRect: drawFocus(option, painter, widget, unit); return true;
    case QStyle::PE_IndicatorTabClose: drawClose(option, painter, unit); return true;
    case QStyle::PE_PanelItemViewItem: drawItemPanel(option, painter, widget, unit); return true;
    case QStyle::PE_IndicatorBranch: drawBranch(option, painter, unit); return true;
    case QStyle::PE_IndicatorDockWidgetResizeHandle: drawResizeHandle(option, painter, unit); return true;
    case QStyle::PE_IndicatorToolBarSeparator: {
        const bool horizontal = has(option, QStyle::State_Horizontal);
        QRect line(0, 0, horizontal ? 1 : option.rect.width() / 2, horizontal ? option.rect.height() / 2 : 1);
        line.moveCenter(option.rect.center());
        painter->fillRect(line, currentTheme().border);
        return true;
    }
    default:
        return drawArrow(element, option, painter, unit) || drawPanel(element, option, painter, widget);
    }
}

}  // namespace je::flat
