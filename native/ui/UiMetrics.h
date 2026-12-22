#pragma once

#include <QApplication>
#include <QFontMetrics>
#include <QMargins>
#include <QtMath>

namespace je {

/// 介面尺寸的基準：程式字型的行高。所有圖示、欄寬、對話框大小都由它推算，
/// 所以改介面字型或縮放時整個介面一起變大變小（螢幕 DPI 由 Qt 另外處理）。
/// The basis of every interface size: the line height of the application font. Icons, column
/// widths and dialog sizes are derived from it, so changing the UI font or scale resizes the whole
/// interface together; screen DPI is handled by Qt on top of this.
inline int uiUnit() {
    return QFontMetrics(QApplication::font()).height();
}

/// 原本以 16 像素行高設計的尺寸，換算成目前字型下的大小。
/// A size designed for a 16-pixel line height, converted to the current font.
inline int scaled(int designPixels) {
    constexpr double kDesignUnit = 16.0;
    return qRound(designPixels * uiUnit() / kDesignUnit);
}

/// 工具視窗上方按鈕列的內距，跟著字型縮放，各面板才一致。
/// The padding of a tool window's button row; it follows the font so every panel matches.
inline QMargins toolBarMargins() {
    constexpr int kHorizontal = 4;
    constexpr int kVertical = 2;
    return {scaled(kHorizontal), scaled(kVertical), scaled(kHorizontal), scaled(kVertical)};
}

/// 按鈕列裡元件之間的距離。面板的外層版面間距是 0，內層不自己設就會跟著變成 0，全部黏在一起。
/// The gap between the items of a button row. A panel's outer layout has no spacing, and an inner one that sets none
/// inherits that, leaving everything stuck together.
inline int toolBarSpacing() {
    constexpr int kSpacing = 4;
    return scaled(kSpacing);
}

}  // namespace je
