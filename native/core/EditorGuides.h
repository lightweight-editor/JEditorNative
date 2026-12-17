#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// 一行開頭空白的寬度（欄數，Tab 對齊到 tabWidth）/ The width of a line's leading whitespace, in columns.
int indentColumns(const QString& line, int tabWidth);

/// 縮排參考線：每一行要畫幾條（縮排層數）。空白行沿用上下兩個非空白行中較淺的那個，
/// 參考線才不會在函式中間的空行斷掉。
/// Indent guides: how many guides each line gets (its indent depth). A blank line takes the smaller
/// depth of the non-blank lines around it, so guides do not break at a blank line inside a function.
QList<int> indentGuideDepths(const QStringList& lines, int indentWidth);

/// 外層的區塊標頭：往上找縮排比較淺的非空白行，由外到內排列（沒有語法樹的語言用來做導覽列與固定行）。
/// The enclosing block headers: non-blank lines above with smaller indentation, outermost first (the
/// breadcrumbs and sticky lines of languages without a syntax tree).
QList<int> indentScopeLines(const QStringList& lines, int line, int tabWidth);

/// 解析「80, 100」這類的視覺參考線欄位 / Parse visual guide columns such as "80, 100".
QList<int> parseGuideColumns(const QString& text);

}  // namespace je
