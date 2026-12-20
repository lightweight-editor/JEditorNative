#pragma once

#include <QList>
#include <QString>
#include <QStringList>

class QAction;
class QMenu;
class QMenuBar;

namespace je {

/// 一組要搬進子選單的項目：選單與子選單的名稱、項目的原文（未翻譯）依顯示順序排列。
/// A group of items to move into a submenu: the menu and submenu names and the items' source texts (untranslated),
/// in display order.
struct MenuGroup {
    const char* menu;
    const char* submenu;
    QList<const char*> items;
};

/// 依表把選單項目搬進子選單：子選單放在第一個被搬的項目原來的位置，已有同名子選單時接在後面；找不到的項目略過。
/// 比對用翻譯後的文字（去掉 & 與 Tab 之後的快捷鍵說明），所以任何介面語言都適用。最後整理多餘的分隔線。
/// Moves menu items into submenus by the table: a submenu takes the place of its first moved item, or is appended
/// to when one of that name exists; missing items are skipped. Matching uses the translated text (without & and the
/// shortcut hint after a tab), so it works in every interface language. Redundant separators are tidied last.
void groupMenuItems(QMenuBar* bar, const QList<MenuGroup>& groups);

/// 去掉開頭、結尾與連續的分隔線（遞迴到子選單）/ Removes leading, trailing and repeated separators, recursively.
void tidySeparators(QMenu* menu);

/// 在整個選單列（含子選單）找原文為 source 的動作，比對翻譯後的文字；找不到回傳 nullptr。
/// Finds the action whose source text is source anywhere in the menu bar, submenus included, by its translated
/// text; nullptr when there is none.
QAction* findMenuAction(QMenuBar* bar, const char* source);

/// 動作的顯示文字，去掉 & 與 Tab 之後的部分 / An action's display text without & and the part after a tab.
QString menuItemText(const QString& text);

}  // namespace je
