#include "core/SelectionRanges.h"

#include "core/TextIndent.h"

#include <QStringView>

#include <algorithm>

namespace je {

namespace {

constexpr QStringView kOpen = u"([{";
constexpr QStringView kClose = u")]}";

bool isWordChar(QChar ch) {
    return ch.isLetterOrNumber() || ch == u'_';
}

// QString::lastIndexOf 的起點為 -1 時會從結尾往回找，所以位置 0 所在的行首要另外處理，
// 否則游標在檔案開頭時會拿到最後一行，空的第一行還會讓區塊迴圈來回跳而卡住。
// lastIndexOf with a start of -1 searches from the end, so position 0 is handled apart: otherwise a caret at the
// top of the file gets the last line, and an empty first line made the block loop bounce back and forth forever.
int lineStartAt(const QString& text, int position) {
    return position <= 0 ? 0 : static_cast<int>(text.lastIndexOf(u'\n', position - 1)) + 1;
}

void add(QList<TextRange>& ranges, int start, int end, int selStart, int selEnd) {
    // 只收嚴格包住選取的範圍 / Only ranges strictly containing the selection count.
    if (start <= selStart && end >= selEnd && (start < selStart || end > selEnd)) {
        ranges.append({start, end});
    }
}

void addWord(const QString& text, int start, int end, QList<TextRange>& ranges) {
    int left = start;
    int right = end;
    while (left > 0 && isWordChar(text[left - 1])) {
        --left;
    }
    while (right < text.size() && isWordChar(text[right])) {
        ++right;
    }
    add(ranges, left, right, start, end);
}

void addQuotes(const QString& text, int start, int end, QList<TextRange>& ranges) {
    const int lineStart = lineStartAt(text, start);
    qsizetype lineEndAt = text.indexOf(u'\n', end);
    const int lineEnd = lineEndAt < 0 ? static_cast<int>(text.size()) : static_cast<int>(lineEndAt);
    for (const QChar quote : {QChar(u'"'), QChar(u'\'')}) {
        const qsizetype open = start > 0 ? text.lastIndexOf(quote, start - 1) : -1;
        const qsizetype close = text.indexOf(quote, end);
        if (open >= lineStart && close >= 0 && close < lineEnd) {
            add(ranges, static_cast<int>(open) + 1, static_cast<int>(close), start, end);
            add(ranges, static_cast<int>(open), static_cast<int>(close) + 1, start, end);
        }
    }
}

void addBrackets(const QString& text, int start, int end, QList<TextRange>& ranges) {
    // 往左找沒配對的開括號，往右找對應的閉括號；一層一層往外 / Walk outwards one bracket pair at a time.
    int depth = 0;
    for (int open = start - 1; open >= 0; --open) {
        const qsizetype closeKind = kClose.indexOf(text[open]);
        if (closeKind >= 0) {
            ++depth;
            continue;
        }
        const qsizetype kind = kOpen.indexOf(text[open]);
        if (kind < 0) {
            continue;
        }
        if (depth > 0) {
            --depth;
            continue;
        }
        int nesting = 0;
        for (int close = open + 1; close < text.size(); ++close) {
            if (text[close] == kOpen[kind]) {
                ++nesting;
            } else if (text[close] == kClose[kind] && nesting-- == 0) {
                if (close >= end) {
                    add(ranges, open + 1, close, start, end);
                    add(ranges, open, close + 1, start, end);
                }
                break;
            }
        }
    }
}

void addLinesAndBlock(const QString& text, int start, int end, QList<TextRange>& ranges) {
    const int lineStart = lineStartAt(text, start);
    const qsizetype endAt = text.indexOf(u'\n', end);
    const int lineEnd = endAt < 0 ? static_cast<int>(text.size()) : static_cast<int>(endAt);
    const QString firstLine = text.mid(lineStart, text.indexOf(u'\n', lineStart) < 0 ? -1 : text.indexOf(u'\n', lineStart) - lineStart);
    const int contentStart = lineStart + static_cast<int>(leadingWhitespace(firstLine).size());
    add(ranges, contentStart, lineEnd, start, end);
    add(ranges, lineStart, std::min(lineEnd + 1, static_cast<int>(text.size())), start, end);
    // 縮排區塊：往上、往下延伸到縮排更淺的非空行 / The indented block: extend while lines are blank or deeper.
    const qsizetype indent = leadingWhitespace(firstLine).size();
    const auto deeper = [&text, indent](int from, int to) {
        const QString line = text.mid(from, to - from);
        return line.trimmed().isEmpty() || leadingWhitespace(line).size() >= indent;
    };
    int blockStart = lineStart;
    while (blockStart > 0) {
        const int previous = lineStartAt(text, blockStart - 1);
        if (!deeper(previous, blockStart - 1) || indent == 0) {
            break;
        }
        blockStart = previous;
    }
    int blockEnd = lineEnd;
    while (blockEnd < text.size() && indent > 0) {
        const qsizetype nextEnd = text.indexOf(u'\n', blockEnd + 1);
        const int next = nextEnd < 0 ? static_cast<int>(text.size()) : static_cast<int>(nextEnd);
        if (!deeper(blockEnd + 1, next)) {
            break;
        }
        blockEnd = next;
    }
    add(ranges, blockStart, std::min(blockEnd + 1, static_cast<int>(text.size())), start, end);
}

}  // namespace

QList<TextRange> enclosingRanges(const QString& text, int start, int end) {
    QList<TextRange> ranges;
    addWord(text, start, end, ranges);
    addQuotes(text, start, end, ranges);
    addBrackets(text, start, end, ranges);
    addLinesAndBlock(text, start, end, ranges);
    add(ranges, 0, static_cast<int>(text.size()), start, end);
    std::sort(ranges.begin(), ranges.end(), [](const TextRange& left, const TextRange& right) {
        return (left.end - left.start) < (right.end - right.start);
    });
    // 只留彼此包含的鏈，避免從字跳到不相干的範圍 / Keep a nested chain only, so no unrelated range is chosen.
    QList<TextRange> chain;
    for (const TextRange& range : ranges) {
        if (chain.isEmpty() || (range.start <= chain.last().start && range.end >= chain.last().end && !(range == chain.last()))) {
            chain.append(range);
        }
    }
    return chain;
}

TextRange expandSelection(const QString& text, int start, int end) {
    const QList<TextRange> ranges = enclosingRanges(text, start, end);
    return ranges.isEmpty() ? TextRange{0, static_cast<int>(text.size())} : ranges.first();
}

}  // namespace je
