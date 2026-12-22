#pragma once

#include <QString>

namespace je::minimap {

/// 每行在 Minimap 上的高度：整份文件放得進就照 maxPixels，放不進就縮小（可以小於 1，表示取樣）。
/// The height of one line on the minimap: maxPixels while the whole file fits, smaller otherwise (below 1 means
/// lines are sampled).
double pixelsPerLine(int lineCount, int height, int maxPixels);

/// 第 y 個像素列畫的是哪一行（夾在文件範圍內）/ The line drawn on pixel row y, clamped to the document.
int lineAt(int y, int lineCount, double pixelsPerLine);

/// 一行在 Minimap 上的上緣 / The top of a line on the minimap.
int topOf(int line, double pixelsPerLine);

/// 一行的長條：開頭空白之後從哪一欄開始、到哪一欄結束；Tab 算 tabWidth 欄，全是空白時長度為 0。
/// A line's bar: the column after its leading whitespace and the column where its text ends; a tab counts as
/// tabWidth columns, and a blank line has no length.
struct Bar {
    int start = 0;
    int end = 0;
};
Bar barFor(const QString& line, int tabWidth);

}  // namespace je::minimap
