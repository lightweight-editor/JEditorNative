#pragma once

#include "core/AppearanceCatalog.h"

namespace je {

/// 由主題的幾個基本色推出控制項要用的色調，外掛主題只給基本色也能得到完整的外觀。
/// The tones controls need, derived from a theme's few base colours, so a plugin theme that only gives
/// those still gets a complete look.
struct UiTones {
    quint32 border;        ///< 分隔線與面板邊緣 / Separators and panel edges.
    quint32 outline;       ///< 輸入欄、核取方塊等可操作元件的外框 / The outline of operable controls.
    quint32 hover;         ///< 清單與平面按鈕的滑過底色 / Rows and flat buttons under the mouse.
    quint32 pressed;       ///< 按下時 / While pressed.
    quint32 raised;        ///< 選單、提示與彈出視窗 / Menus, tool tips and popups.
    quint32 control;       ///< 一般按鈕的底色 / An ordinary button.
    quint32 controlHover;  ///< 一般按鈕的滑過底色 / An ordinary button under the mouse.
    quint32 accentText;    ///< 強調色底上的文字 / Text on the accent colour.
    quint32 selectionText; ///< 選取列上的文字 / Text on a selected row.
    quint32 link;          ///< 強調色當文字用時，夠清楚的版本 / The accent, legible when used as text.
    quint32 success;
    quint32 warning;
    quint32 error;
    quint32 info;
};

/// WCAG 的對比值，1 到 21 / The WCAG contrast ratio, 1 to 21.
double contrastRatio(quint32 first, quint32 second);

/// 從 from 往 to 走 amount（0 到 1）/ Move amount (0 to 1) of the way from one colour to another.
quint32 mixColors(quint32 from, quint32 to, double amount);

/// 把顏色往深或淺調，直到和背景的對比達到 ratio / Darken or lighten a colour until it reaches the ratio on a background.
quint32 readableOn(quint32 color, quint32 background, double ratio);

UiTones uiTones(const UiPalette& palette);

}  // namespace je
