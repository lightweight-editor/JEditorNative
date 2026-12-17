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

/// 並排差異：左邊是舊版、右邊是新版，變更的區塊對齊並上色，兩欄一起捲動；有統一格式文字時另放一頁。
/// A side-by-side diff: the old version on the left, the new on the right, changed blocks aligned and
/// coloured, both columns scrolling together; unified text, when given, goes on a second page.
void showSideBySideDiff(QWidget* parent, const QString& title, const QString& leftTitle, const QString& leftText,
                        const QString& rightTitle, const QString& rightText, const QString& unifiedText = {});

}  // namespace je
