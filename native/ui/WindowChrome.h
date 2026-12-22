#pragma once

class QWidget;

/// 視窗外框的小調整，由作業系統的視窗管理員負責畫，程式不必自己做透明或陰影。不支援的系統上什麼都不做。
/// Small touches to window frames, drawn by the system's window manager, so the program needs no
/// translucency or shadows of its own. On systems without support nothing happens.
namespace je::chrome {

/// 標題列的底色與文字跟著目前主題（Windows 11）；主題改變時再呼叫一次。
/// Give a title bar the current theme's colours (Windows 11); call again after a theme change.
void tintTitleBar(QWidget* window);

/// 選單、下拉清單與提示用小圓角 / Small rounded corners for menus, combo lists and tool tips.
void roundPopup(QWidget* popup);

/// 讓所有視窗與對話框的標題列都跟著主題；啟動時裝一次
/// Keep the title bar of every window and dialog in the theme's colours; installed once at start-up.
void followTheme();

}  // namespace je::chrome
