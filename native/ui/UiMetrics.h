#pragma once

#include <QApplication>
#include <QFontMetrics>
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

}  // namespace je
