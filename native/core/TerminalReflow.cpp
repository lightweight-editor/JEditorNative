#include "core/TerminalReflow.h"

#include <algorithm>
#include <utility>

namespace je {

namespace {

bool isBlankCell(const TermCell& cell) {
    return cell.ch == U' ' && cell.flags == 0 && cell.bg == TermColor{};
}

// 一行在邏輯行裡佔的格數：接續的行去掉換行留白，最後一行去掉尾端空白
// How many cells a line gives its logical line: a continued line loses its wrap pad, the last line its
// trailing blanks.
int logicalLength(const TermLine& line, bool last) {
    int length = static_cast<int>(line.cells.size());
    const auto cellAt = [&line](int column) -> const TermCell& { return line.cells[static_cast<std::size_t>(column)]; };
    if (length > 0 && (cellAt(length - 1).flags & kCellWrapPad) != 0) {
        --length;
    }
    while (last && length > 0 && isBlankCell(cellAt(length - 1))) {
        --length;
    }
    return length;
}

class Reflower {
public:
    Reflower(int columns, ReflowCursor& cursor) : columns_(columns), input_(cursor), cursor_(cursor) {}

    std::vector<SharedTermLine> run(const std::vector<SharedTermLine>& lines) {
        out_.reserve(lines.size());
        std::size_t first = 0;
        while (first < lines.size()) {
            std::size_t last = first;
            while (last + 1 < lines.size() && lines[last]->wrapped) {
                ++last;
            }
            const bool hasCursor = input_.line >= static_cast<int>(first) && input_.line <= static_cast<int>(last);
            // 大多數的行原本就放得下也沒有接續：直接共用，不必複製
            // Most lines already fit and continue nowhere: share them instead of copying.
            if (first == last && !hasCursor && fits(*lines[first])) {
                out_.push_back(lines[first]);
            } else {
                rewrap(lines, first, last, hasCursor);
            }
            first = last + 1;
        }
        return std::move(out_);
    }

private:
    int column() const { return static_cast<int>(current_.cells.size()); }

    bool fits(const TermLine& line) const {
        const auto size = static_cast<int>(line.cells.size());
        return !line.wrapped && size <= columns_ && logicalLength(line, true) == size;
    }

    // 游標在邏輯行裡的位置；等著換行的游標算在最後一個字之後
    // The cursor's place in its logical line; a cursor waiting to wrap counts as after the last character.
    int cursorOffset(const std::vector<SharedTermLine>& lines, std::size_t first) const {
        int offset = input_.column + (input_.wrapPending ? 1 : 0);
        for (std::size_t at = first; at < static_cast<std::size_t>(input_.line); ++at) {
            offset += logicalLength(*lines[at], false);
        }
        return offset;
    }

    void rewrap(const std::vector<SharedTermLine>& lines, std::size_t first, std::size_t last, bool hasCursor) {
        const int cursorAt = hasCursor ? cursorOffset(lines, first) : -1;
        int index = 0;
        for (std::size_t at = first; at <= last; ++at) {
            const TermLine& line = *lines[at];
            const int length = logicalLength(line, at == last);
            for (int each = 0; each < length; ++each, ++index) {
                place(line.cells[static_cast<std::size_t>(each)], index == cursorAt);
            }
        }
        if (hasCursor && cursorAt >= index) {
            placeCursorAfter(cursorAt - index);
        }
        finishLine(false);
    }

    void place(const TermCell& cell, bool cursorHere) {
        if ((cell.flags & kCellWideTail) != 0) {
            placeTail(cell, cursorHere);
            return;
        }
        TermCell copy = cell;
        int width = (cell.flags & kCellWide) != 0 ? 2 : 1;
        if (width == 2 && columns_ < 2) {
            // 一格寬的終端機放不下寬字元，與輸出時一樣當成一格 / One column cannot hold a wide character.
            copy.flags &= static_cast<quint8>(~kCellWide);
            width = 1;
        }
        if (column() + width > columns_) {
            // 寬字元放不下行尾時整個換到下一行，留下的那格標成換行留白
            // A wide character that does not fit wraps whole; the cell left behind is marked as wrap padding.
            if (column() < columns_) {
                TermCell pad;
                pad.flags = kCellWrapPad;
                current_.cells.push_back(pad);
            }
            finishLine(true);
        }
        if (cursorHere) {
            markCursor();
        }
        current_.cells.push_back(copy);
        headPlaced_ = width == 2;
    }

    void placeTail(const TermCell& cell, bool cursorHere) {
        if (cursorHere) {
            markCursor();
        }
        // 沒有左半的右半（一格寬或原本就斷掉）直接丟掉 / A right half without its left half is dropped.
        if (headPlaced_) {
            current_.cells.push_back(cell);
        }
        headPlaced_ = false;
    }

    void markCursor() {
        cursor_.line = static_cast<int>(out_.size());
        cursor_.column = std::min(column(), columns_ - 1);
        cursor_.wrapPending = false;
    }

    // 游標在內容之後（例如提示字元後的空白）：同一行往後數，超出寬度就停在最後一格
    // The cursor is past the content (say after a prompt's trailing space): count on along the line and
    // stop at the last column when it runs past the width.
    void placeCursorAfter(int extra) {
        const int target = column() + extra;
        cursor_.line = static_cast<int>(out_.size());
        cursor_.wrapPending = target == columns_;
        cursor_.column = std::min(target, columns_ - 1);
    }

    void finishLine(bool wrapped) {
        current_.wrapped = wrapped;
        current_.cells.shrink_to_fit();
        out_.push_back(std::make_shared<const TermLine>(std::move(current_)));
        current_ = TermLine{};
        headPlaced_ = false;
    }

    int columns_;
    const ReflowCursor input_;
    ReflowCursor& cursor_;
    std::vector<SharedTermLine> out_;
    TermLine current_;
    bool headPlaced_ = false;
};

}  // namespace

std::vector<SharedTermLine> reflowTerminalLines(const std::vector<SharedTermLine>& lines, int columns,
                                                ReflowCursor& cursor) {
    return Reflower(std::max(1, columns), cursor).run(lines);
}

}  // namespace je
