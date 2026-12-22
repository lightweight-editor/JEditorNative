// FlatPainter 的選單、捲軸、下拉選單、數字欄與群組框 / Menus, scroll bars, combo boxes, spin boxes and group boxes of FlatPainter.

#include "ui/FlatPainter.h"

#include "ui/Icons.h"
#include "ui/Theme.h"

#include <QPainter>
#include <QStyleOption>

#include <algorithm>

namespace je::flat {

namespace {

constexpr double kMenuPadding = 0.55;
constexpr double kMenuRowPadding = 0.42;
constexpr double kMenuArrowColumn = 1.4;
constexpr double kShortcutGap = 1.6;
constexpr double kSeparatorHeight = 0.55;
constexpr double kMinimumThumb = 1.8;
constexpr double kThumbInset = 0.17;
constexpr double kThumbHoverInset = 0.09;
constexpr qreal kThumbIdle = 0.22;
constexpr qreal kThumbHover = 0.42;
constexpr double kArrowColumn = 0.95;
constexpr qreal kDisabledOpacity = 0.45;
constexpr qreal kMenuBarHover = 0.1;

QColor translucent(QColor color, qreal alpha) {
    color.setAlphaF(static_cast<float>(alpha));
    return color;
}

qreal radiusFor(int unit) {
    return unit / 3.5;
}

int part(int unit, double ratio) {
    return qRound(unit * ratio);
}

// 有核取項目或圖示的選單，左邊整欄讓給記號 / A menu with checkable items or icons gives its left column to the marks.
int markColumn(const QStyleOptionMenuItem& option, int unit) {
    const int padding = part(unit, kMenuPadding);
    const int mark = std::max(option.maxIconWidth, option.menuHasCheckableItems ? unit : 0);
    return mark > 0 ? padding + mark + padding / 2 : padding;
}

void drawMenuMark(const QStyleOptionMenuItem& option, QPainter* painter, const QRect& row, int unit) {
    const Theme& theme = currentTheme();
    QRect mark(row.left(), row.top(), markColumn(option, unit), row.height());
    QRect box(0, 0, unit, unit);
    box.moveCenter(mark.center());
    if (!option.icon.isNull()) {
        const auto mode = option.state.testFlag(QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled;
        option.icon.paint(painter, box, Qt::AlignCenter, mode, option.checked ? QIcon::On : QIcon::Off);
        return;
    }
    if (!option.checked || option.checkType == QStyleOptionMenuItem::NotCheckable) {
        return;
    }
    if (option.checkType == QStyleOptionMenuItem::Exclusive) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(theme.link);
        painter->drawEllipse(QRectF(box).center(), unit / 6.0, unit / 6.0);
        painter->restore();
        return;
    }
    paintIcon(painter, IconId::Check, box, theme.link);
}

// 有標題的分隔線把標題當成小節名稱 / A separator with a title works as a section heading.
void drawMenuSeparator(const QStyleOptionMenuItem& option, QPainter* painter, int unit) {
    const Theme& theme = currentTheme();
    const int padding = part(unit, kMenuPadding);
    if (!option.text.isEmpty()) {
        painter->save();
        painter->setFont(option.font);
        painter->setPen(theme.mutedForeground);
        painter->drawText(option.rect.adjusted(padding, 0, -padding, 0), Qt::AlignVCenter | Qt::TextSingleLine, option.text);
        painter->restore();
        return;
    }
    painter->fillRect(QRect(option.rect.left() + padding, option.rect.center().y(), option.rect.width() - 2 * padding, 1), theme.border);
}

int textFlags(bool mnemonics) {
    return Qt::AlignVCenter | Qt::TextSingleLine | (mnemonics ? Qt::TextShowMnemonic : Qt::TextHideMnemonic);
}

}  // namespace

QSize menuItemSize(const QStyleOptionMenuItem& option, const QSize& contents, int unit) {
    if (option.menuItemType == QStyleOptionMenuItem::Separator && option.text.isEmpty()) {
        return {unit, part(unit, kSeparatorHeight)};
    }
    const int shortcut = option.reservedShortcutWidth > 0 ? part(unit, kShortcutGap) : 0;
    const int right = option.menuItemType == QStyleOptionMenuItem::SubMenu ? part(unit, kMenuArrowColumn) : part(unit, kMenuPadding);
    return {contents.width() + markColumn(option, unit) + shortcut + right,
            std::max(contents.height(), unit) + part(unit, kMenuRowPadding)};
}

void drawMenuItem(const QStyleOptionMenuItem& option, QPainter* painter, bool mnemonics, int unit) {
    const Theme& theme = currentTheme();
    if (option.menuItemType == QStyleOptionMenuItem::Separator) {
        drawMenuSeparator(option, painter, unit);
        return;
    }
    const bool enabled = option.state.testFlag(QStyle::State_Enabled);
    if (option.state.testFlag(QStyle::State_Selected) && enabled) {
        roundedRect(painter, option.rect, theme.uiSelection, Qt::transparent, radiusFor(unit));
    }
    drawMenuMark(option, painter, option.rect, unit);
    const qsizetype tab = option.text.indexOf(u'\t');
    const QString label = tab < 0 ? option.text : option.text.left(tab);
    const int right = option.menuItemType == QStyleOptionMenuItem::SubMenu ? part(unit, kMenuArrowColumn) : part(unit, kMenuPadding);
    const QRect text = option.rect.adjusted(markColumn(option, unit), 0, -right, 0);
    painter->save();
    if (!enabled) {
        painter->setOpacity(kDisabledOpacity);
    }
    QFont font = option.font;
    font.setBold(font.bold() || option.menuItemType == QStyleOptionMenuItem::DefaultItem);
    painter->setFont(font);
    const bool selected = option.state.testFlag(QStyle::State_Selected) && enabled;
    painter->setPen(selected ? theme.selectionText : theme.foreground);
    painter->drawText(text, textFlags(mnemonics) | Qt::AlignLeft, label);
    if (tab >= 0) {
        painter->setPen(selected ? theme.selectionText : theme.mutedForeground);
        painter->drawText(text, Qt::AlignVCenter | Qt::TextSingleLine | Qt::AlignRight, option.text.mid(tab + 1));
    }
    if (option.menuItemType == QStyleOptionMenuItem::SubMenu) {
        const QRect arrow(option.rect.right() - unit, option.rect.top(), unit, option.rect.height());
        chevron(painter, arrow, Qt::RightArrow, theme.mutedForeground, unit);
    }
    painter->restore();
}

void drawMenuBarItem(const QStyleOptionMenuItem& option, QPainter* painter, bool mnemonics, int unit) {
    const Theme& theme = currentTheme();
    painter->fillRect(option.rect, theme.windowBackground);
    const bool open = option.state.testFlag(QStyle::State_Sunken);
    if (open || option.state.testFlag(QStyle::State_Selected)) {
        const int inset = std::max(1, unit / 8);
        roundedRect(painter, option.rect.adjusted(0, inset, 0, -inset), open ? theme.uiSelection : translucent(theme.foreground, kMenuBarHover),
                    Qt::transparent, radiusFor(unit));
    }
    painter->save();
    painter->setPen(open ? theme.selectionText : option.state.testFlag(QStyle::State_Enabled) ? theme.foreground : theme.mutedForeground);
    painter->drawText(option.rect, textFlags(mnemonics) | Qt::AlignHCenter, option.text);
    painter->restore();
}

QRect scrollBarRect(const QStyleOptionSlider& option, QStyle::SubControl control, int unit) {
    // 沒有兩端的箭頭按鈕，整條都是滑軌 / There are no arrow buttons; the whole bar is the groove.
    if (control == QStyle::SC_ScrollBarGroove) {
        return option.rect;
    }
    const bool horizontal = option.orientation == Qt::Horizontal;
    const int length = horizontal ? option.rect.width() : option.rect.height();
    int thumb = length;
    if (option.maximum != option.minimum) {
        const qint64 range = static_cast<qint64>(option.maximum) - option.minimum;
        thumb = static_cast<int>(static_cast<qint64>(option.pageStep) * length / (range + option.pageStep));
        thumb = std::min(length, std::max(thumb, part(unit, kMinimumThumb)));
    }
    const int start = QStyle::sliderPositionFromValue(option.minimum, option.maximum, option.sliderPosition, length - thumb, option.upsideDown);
    const auto along = [&option, horizontal](int from, int size) {
        return horizontal ? QRect(option.rect.left() + from, option.rect.top(), size, option.rect.height())
                          : QRect(option.rect.left(), option.rect.top() + from, option.rect.width(), size);
    };
    switch (control) {
    case QStyle::SC_ScrollBarSlider: return along(start, thumb);
    case QStyle::SC_ScrollBarSubPage: return along(0, start);
    case QStyle::SC_ScrollBarAddPage: return along(start + thumb, length - start - thumb);
    default: return {};
    }
}

void drawScrollBar(const QStyleOptionSlider& option, QPainter* painter, const QRect& thumb, int unit) {
    painter->fillRect(option.rect, option.palette.base());
    if (option.maximum == option.minimum) {
        return;
    }
    const bool active = option.state.testFlag(QStyle::State_MouseOver) || option.state.testFlag(QStyle::State_Sunken);
    const int inset = std::max(1, part(unit, active ? kThumbHoverInset : kThumbInset));
    const bool horizontal = option.orientation == Qt::Horizontal;
    const QRect shape = horizontal ? thumb.adjusted(1, inset, -1, -inset) : thumb.adjusted(inset, 1, -inset, -1);
    // 捲軸的底色跟著所在的編輯區或清單，滑塊用文字色的透明版本，兩者深淺不同時也看得見
    // The groove takes the colour of its editor or list; the thumb is a translucent text colour, visible on both.
    const QColor ink = option.palette.color(QPalette::Text);
    roundedRect(painter, shape, translucent(ink, active ? kThumbHover : kThumbIdle), Qt::transparent,
                (horizontal ? shape.height() : shape.width()) / 2.0);
}

void drawSlider(const QStyleOptionSlider& option, QPainter* painter, const QRect& handle, int unit) {
    const Theme& theme = currentTheme();
    const bool horizontal = option.orientation == Qt::Horizontal;
    const int thickness = std::max(2, unit / 5);
    QRect groove = horizontal ? QRect(option.rect.left(), 0, option.rect.width(), thickness) : QRect(0, option.rect.top(), thickness, option.rect.height());
    if (horizontal) {
        groove.moveTop(option.rect.center().y() - thickness / 2);
    } else {
        groove.moveLeft(option.rect.center().x() - thickness / 2);
    }
    roundedRect(painter, groove, theme.pressed, Qt::transparent, thickness / 2.0);
    QRect done = groove;
    if (horizontal) {
        done.setRight(handle.center().x());
    } else {
        done.setTop(handle.center().y());
    }
    painter->save();
    if (!option.state.testFlag(QStyle::State_Enabled)) {
        painter->setOpacity(kDisabledOpacity);
    }
    roundedRect(painter, done, theme.accent, Qt::transparent, thickness / 2.0);
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    painter->setBrush(theme.accent);
    const qreal radius = std::min(handle.width(), handle.height()) / 2.6;
    painter->drawEllipse(QRectF(handle).center(), radius, radius);
    painter->restore();
}

void drawComboBox(const QStyleOptionComboBox& option, QPainter* painter, const QRect& arrow, int unit) {
    if (option.frame) {
        drawField(option, painter, option.rect, unit);
    } else if (option.state.testFlag(QStyle::State_MouseOver) && option.state.testFlag(QStyle::State_Enabled)) {
        // 沒有外框的下拉選單（標題列）只在滑過時顯示底色 / A frameless box, as in the header, shows a fill only under the mouse.
        roundedRect(painter, option.rect, translucent(currentTheme().foreground, kMenuBarHover), Qt::transparent, radiusFor(unit));
    }
    const Theme& theme = currentTheme();
    const bool enabled = option.state.testFlag(QStyle::State_Enabled);
    chevron(painter, arrow, Qt::DownArrow, enabled ? theme.mutedForeground : theme.outline, unit);
}

void drawSpinBox(const QStyleOptionSpinBox& option, QPainter* painter, const QRect& up, const QRect& down, int unit) {
    if (option.frame) {
        drawField(option, painter, option.rect, unit);
    }
    if (option.buttonSymbols == QAbstractSpinBox::NoButtons) {
        return;
    }
    const Theme& theme = currentTheme();
    const auto button = [&option, &theme, painter, unit](const QRect& rect, QStyle::SubControl control, Qt::ArrowType arrow, bool enabled) {
        const bool active = option.activeSubControls == control && option.state.testFlag(QStyle::State_MouseOver);
        if (active && enabled) {
            roundedRect(painter, rect, theme.pressed, Qt::transparent, radiusFor(unit) / 2);
        }
        chevron(painter, rect, arrow, !enabled ? theme.border : active ? theme.foreground : theme.mutedForeground, unit);
    };
    const bool enabled = option.state.testFlag(QStyle::State_Enabled);
    button(up, QStyle::SC_SpinBoxUp, Qt::UpArrow, enabled && option.stepEnabled.testFlag(QAbstractSpinBox::StepUpEnabled));
    button(down, QStyle::SC_SpinBoxDown, Qt::DownArrow, enabled && option.stepEnabled.testFlag(QAbstractSpinBox::StepDownEnabled));
}

void drawGroupBox(const QStyleOptionGroupBox& option, QPainter* painter, const QRect& label, int unit) {
    const Theme& theme = currentTheme();
    painter->save();
    QFont font = painter->font();
    font.setBold(true);
    painter->setFont(font);
    painter->setPen(option.state.testFlag(QStyle::State_Enabled) ? theme.foreground : theme.mutedForeground);
    const int width = QFontMetrics(font).horizontalAdvance(option.text);
    const QRect text(label.left(), label.top(), std::max(label.width(), width + unit / 4), label.height());
    if (option.subControls.testFlag(QStyle::SC_GroupBoxLabel) && !option.text.isEmpty()) {
        painter->drawText(text, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine | Qt::TextHideMnemonic, option.text);
    }
    painter->restore();
    // 像 PyCharm 的設定頁：標題右邊拉一條線，不用整個框起來 / As in PyCharm's settings: a line beside the title instead of a box.
    const int start = option.text.isEmpty() ? option.rect.left() : text.right() + unit / 3;
    const int y = option.text.isEmpty() ? option.rect.top() : label.center().y();
    painter->fillRect(QRect(start, y, option.rect.right() - start, 1), theme.border);
}

int menuArrowWidth(int unit) {
    return part(unit, kArrowColumn);
}

bool showsMenuArrow(const QStyleOptionToolButton& option) {
    return option.features.testFlag(QStyleOptionToolButton::HasMenu) && !option.text.isEmpty()
           && option.toolButtonStyle != Qt::ToolButtonIconOnly && option.toolButtonStyle != Qt::ToolButtonTextUnderIcon;
}

}  // namespace je::flat
