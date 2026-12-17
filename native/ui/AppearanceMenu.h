#pragma once

class QMenu;
class QWidget;

namespace je {

/// 在 View 選單加入 Appearance 子選單：主題、編輯器配色、元件樣式、匯入配色與縮放。
/// 清單在選單打開時才建立，平時不佔任何東西。
/// Add the Appearance submenu to the View menu: theme, editor colour scheme, widget style, scheme
/// import and zoom. The lists are built when the menu opens, so they cost nothing otherwise.
void addAppearanceMenu(QMenu* view, QWidget* parent);

}  // namespace je
