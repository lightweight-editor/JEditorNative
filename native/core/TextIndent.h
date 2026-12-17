#pragma once

#include <QString>

namespace je {

/// 一行開頭的空白 / The whitespace at the start of a line.
QString leadingWhitespace(const QString& line);

/// PyCharm 的「貼上時縮排到游標處」：把多行文字整段平移，第一行從游標開始，其餘各行保留彼此的相對縮排。
/// firstLineOpensBlock 讓從行中間複製（第一行沒有縮排）的區塊也能推算出原本的基準縮排。
/// PyCharm's "indent to caret on paste": shift a multi-line text as a whole so its first line starts at
/// the caret and the other lines keep their indentation relative to each other. When the first line
/// has no indentation (copied from the middle of a line), the base is inferred from the other lines,
/// one indent step shallower when the first line opens a block.
QString reindentPastedText(const QString& text, const QString& targetIndent, int indentWidth);

}  // namespace je
