#pragma once

#include <QString>

class QWidget;

namespace je {

/// 在非強制回應的視窗裡顯示一段統一差異格式文字，新增與刪除的行分別上色。
/// Show unified diff text in a modeless window, with added and removed lines coloured.
///
/// Deliberately simple: a read-only plain-text view and a line-prefix highlighter, no side-by-side
/// layout, so opening a diff costs next to nothing.
void showDiffWindow(QWidget* parent, const QString& title, const QString& diffText);

}  // namespace je
