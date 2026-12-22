#pragma once

#include <QStyle>

class QPainter;
class QStyleOption;
class QStyleOptionButton;
class QStyleOptionComboBox;
class QStyleOptionGroupBox;
class QStyleOptionHeader;
class QStyleOptionMenuItem;
class QStyleOptionProgressBar;
class QStyleOptionSlider;
class QStyleOptionSpinBox;
class QStyleOptionTab;
class QStyleOptionToolButton;

/// AdaptiveStyle 的繪製部分：平面、圓角、跟著目前主題的色調。尺寸都由 unit（介面字型的行高）推算，
/// 這裡只負責畫，不決定大小與行為。
/// The painting half of AdaptiveStyle: flat, rounded and in the current theme's tones. Every size derives
/// from unit, the UI font's line height. This code only paints; sizes and behaviour are decided elsewhere.
namespace je::flat {

void roundedRect(QPainter* painter, const QRectF& rect, const QColor& fill, const QColor& edge, qreal radius);
void chevron(QPainter* painter, const QRectF& rect, Qt::ArrowType direction, const QColor& color, int unit);

/// 有自己的畫法就畫好並回傳 true；其餘交回底層樣式 / True when painted here; otherwise the base style takes over.
bool drawPrimitive(QStyle::PrimitiveElement element, const QStyleOption& option, QPainter* painter,
                   const QWidget* widget, int unit);

/// 停用、滑過、按下的按鈕底色與外框 / The fill and edge of a button, disabled, hovered or pressed.
void drawButton(const QStyleOptionButton& option, QPainter* painter, int unit);
/// 輸入欄、下拉選單與數字欄共用的外框 / The frame shared by line edits, combo boxes and spin boxes.
void drawField(const QStyleOption& option, QPainter* painter, const QRect& rect, int unit);
void drawTab(const QStyleOptionTab& option, QPainter* painter, int unit);
void drawHeader(const QStyleOptionHeader& option, QPainter* painter);
void drawProgress(const QStyleOptionProgressBar& option, QPainter* painter, int unit);

// 選單 / Menus
QSize menuItemSize(const QStyleOptionMenuItem& option, const QSize& contents, int unit);
void drawMenuItem(const QStyleOptionMenuItem& option, QPainter* painter, bool mnemonics, int unit);
void drawMenuBarItem(const QStyleOptionMenuItem& option, QPainter* painter, bool mnemonics, int unit);

// 複合控制項 / Complex controls
QRect scrollBarRect(const QStyleOptionSlider& option, QStyle::SubControl part, int unit);
void drawScrollBar(const QStyleOptionSlider& option, QPainter* painter, const QRect& thumb, int unit);
void drawSlider(const QStyleOptionSlider& option, QPainter* painter, const QRect& handle, int unit);
void drawComboBox(const QStyleOptionComboBox& option, QPainter* painter, const QRect& arrow, int unit);
void drawSpinBox(const QStyleOptionSpinBox& option, QPainter* painter, const QRect& up, const QRect& down, int unit);
void drawGroupBox(const QStyleOptionGroupBox& option, QPainter* painter, const QRect& label, int unit);
/// 右下角或右側的展開箭頭佔的寬度 / The width the menu arrow of a tool button takes.
int menuArrowWidth(int unit);
/// 按鈕有選單而且顯示文字時，箭頭放在文字右邊 / A tool button with a menu and a label shows its arrow beside the label.
bool showsMenuArrow(const QStyleOptionToolButton& option);

/// 在主視窗（含浮動的工具視窗）裡，清單與編輯區不畫外框；對話框裡才畫
/// Lists and text areas in the main window (floating tool windows too) are frameless; those in dialogs are not.
bool isFrameless(const QWidget* widget);

}  // namespace je::flat
