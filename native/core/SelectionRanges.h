#pragma once

#include <QList>
#include <QString>

namespace je {

/// 一段文字範圍 [start, end) / A text range [start, end).
struct TextRange {
    int start = 0;
    int end = 0;
    friend bool operator==(const TextRange&, const TextRange&) = default;
};

/// 沒有語法樹時的 Extend Selection：從小到大列出包住 [start, end) 的範圍——字、引號內、括號內、含括號、
/// 該行內容、整行、同縮排的區塊、整份文件。每一個都嚴格大於前一個。
/// Extend Selection without a syntax tree: the ranges enclosing [start, end), smallest first — word,
/// inside quotes, inside brackets, with the brackets, the line's content, the whole line, the block of
/// equal or deeper indentation, the whole document. Each strictly contains the previous one.
QList<TextRange> enclosingRanges(const QString& text, int start, int end);

/// 下一個比 [start, end) 大的範圍；沒有時回傳整份文件 / The next range larger than [start, end), or the document.
TextRange expandSelection(const QString& text, int start, int end);

}  // namespace je
