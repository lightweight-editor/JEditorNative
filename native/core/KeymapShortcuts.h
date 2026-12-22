#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace je::keymap {

/// 鍵盤配置頁每一列的快捷鍵文字，多個快捷鍵以 ", " 分隔 / The shortcut text of one keymap row; several
/// shortcuts are separated by ", ".
QStringList shortcutParts(const QString& row);

/// 除了 self 之外，已經用了 shortcut 的列；shortcut 是空的時沒有衝突。
/// Rows other than self that already use shortcut; an empty shortcut conflicts with nothing.
QList<int> conflictingRows(const QStringList& rows, int self, const QString& shortcut);

/// 拿掉一列裡的某個快捷鍵，其餘照原順序 / A row's text without one shortcut, the rest in their order.
QString withoutShortcut(const QString& row, const QString& shortcut);

}  // namespace je::keymap
