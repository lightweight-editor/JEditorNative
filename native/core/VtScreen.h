#pragma once

#include "core/TerminalMouse.h"

#include <QString>
#include <QStringView>
#include <QtGlobal>

#include <array>
#include <deque>
#include <memory>
#include <vector>

namespace je {

/// 終端機的顏色壓成 32 位元：預設、256 色索引或 24 位元 RGB；格子才會小。
/// A terminal colour packed into 32 bits (default, 256-colour index or 24-bit RGB), keeping cells small.
struct TermColor {
    enum class Kind : quint8 { Default = 0, Indexed = 1, Rgb = 2 };
    static constexpr int kKindShift = 24;
    static constexpr quint32 kValueMask = 0xFFFFFF;
    static constexpr quint32 kIndexMask = 0xFF;

    quint32 packed = 0;

    static TermColor fromIndex(int index);
    static TermColor fromRgb(int red, int green, int blue);
    Kind kind() const { return static_cast<Kind>(packed >> kKindShift); }
    int index() const { return static_cast<int>(packed & kIndexMask); }
    quint32 rgb() const { return packed & kValueMask; }
    bool operator==(const TermColor&) const = default;
};

/// 格子的屬性旗標 / Cell attribute flags.
enum CellFlag : quint8 {
    kCellBold = 1 << 0,
    kCellItalic = 1 << 1,
    kCellUnderline = 1 << 2,
    kCellInverse = 1 << 3,
    // 寬字元（中日韓）佔兩格：左格標 Wide，右格標 WideTail 且不畫字
    // A wide (CJK) character takes two cells: the left is Wide, the right is WideTail and draws nothing.
    kCellWide = 1 << 4,
    kCellWideTail = 1 << 5,
    // 寬字元放不下行尾而換行時留下的空格；重新排行時丟掉，複製時也不算
    // The blank left at the end of a line when a wide character wrapped whole; reflow drops it and
    // copying skips it.
    kCellWrapPad = 1 << 6,
};

struct TermCell {
    char32_t ch = U' ';
    TermColor fg;
    TermColor bg;
    quint8 flags = 0;
    bool operator==(const TermCell&) const = default;
};

/// 一行格子；wrapped 表示這行是自動換行接到下一行的（複製時不插入換行）。
/// One line of cells; wrapped means it continues on the next line (no line break when copied).
struct TermLine {
    std::vector<TermCell> cells;
    bool wrapped = false;
};

/// 自上次取走後變動過的螢幕列範圍；full 表示整個畫面都要重畫（例如捲動過）。
/// The screen rows changed since last taken; full means everything must be repainted (e.g. after scrolling).
struct DirtyRegion {
    int first = -1;
    int last = -1;
    bool full = false;
    bool isEmpty() const { return !full && first < 0; }
};

/// 字元在終端機裡佔幾格：0（組合字元）、1 或 2（東亞寬字元與表情符號）。
/// How many cells a character takes: 0 (combining), 1, or 2 (East Asian wide and emoji).
int terminalCharWidth(char32_t ch);

/// 純邏輯的 VT100/xterm 終端機模擬：吃已解碼的文字，維護格子、游標、捲動區、回捲與替代畫面。
/// A pure-logic VT100/xterm emulator: fed decoded text, it keeps the cells, cursor, scroll region,
/// scrollback and alternate screen. Unknown sequences are consumed and ignored.
class VtScreen {
public:
    static constexpr int kDefaultScrollback = 5000;

    VtScreen(int columns, int rows, int scrollbackLimit = kDefaultScrollback);

    void feed(QStringView text);
    void resize(int columns, int rows);

    int columns() const { return columns_; }
    int rows() const { return rows_; }
    int cursorRow() const { return cursorRow_; }
    int cursorColumn() const { return cursorColumn_; }
    bool cursorVisible() const { return cursorVisible_; }
    bool bracketedPaste() const { return bracketedPaste_; }
    bool applicationCursorKeys() const { return applicationCursorKeys_; }
    /// 程式要知道視窗焦點變化（ESC [ I / ESC [ O）/ The program wants focus changes reported.
    bool focusReporting() const { return focusReporting_; }
    bool alternateScreen() const { return active_ == kAlternate; }
    /// 滑鼠回報的模式與編碼 / The mouse reporting mode and encoding.
    MouseTracking mouseTracking() const { return mouseTracking_; }
    MouseEncoding mouseEncoding() const { return mouseEncoding_; }
    /// 替代畫面裡滾輪送方向鍵（DECSET 1007，預設開啟）/ The wheel sends arrows in the alternate screen (DECSET 1007, on by default).
    bool alternateScroll() const { return alternateScroll_; }
    /// 每次重新排行就加一，選取範圍藉此知道行號已經失效。
    /// Grows with every reflow, so a selection knows its line numbers no longer hold.
    quint64 layoutGeneration() const { return layoutGeneration_; }
    QString title() const { return title_; }
    /// 程式想引起注意的次數（響鈴，或 OSC 9、777 的桌面通知）與最後一次的文字；響鈴沒有文字
    /// How often the program asked for attention, by a bell or a desktop notification (OSC 9, 777), and the last text. A bell has none.
    int attentionCount() const { return attentionCount_; }
    QString attentionText() const { return attentionText_; }

    /// 回捲行數與全部行數（回捲在前、畫面在後）/ Scrollback lines, and all lines (scrollback first, then screen).
    int historySize() const { return static_cast<int>(history_.size()); }
    int lineCount() const { return historySize() + rows_; }
    /// 第 index 行（0 是最舊的回捲行）；回捲行可能比畫面寬度短 / Line index (0 is the oldest; scrollback lines may be short).
    const TermLine& line(int index) const;
    const TermLine& screenLine(int row) const { return buffer().lines[static_cast<std::size_t>(row)]; }
    /// 因超過回捲上限而丟掉的行數，用來讓選取範圍保持在同一段文字上。
    /// Lines dropped past the scrollback limit, so a selection can stay on the same text.
    qint64 droppedLines() const { return dropped_; }

    QString lineText(int index) const;
    /// 從 (fromLine, fromColumn) 到 (toLine, toColumn)（不含）的文字 / Text from one position up to (not including) another.
    QString text(int fromLine, int fromColumn, int toLine, int toColumn) const;

    /// 要回給程式的回應（例如游標位置報告）/ Replies owed to the program, such as a cursor position report.
    QString takeReplies();
    DirtyRegion takeDirty();
    bool takeTitleChanged();

private:
    enum class State { Ground, Escape, Csi, Osc, OscEscape, IgnoreString, IgnoreStringEscape, SkipOne };
    static constexpr int kPrimary = 0;
    static constexpr int kAlternate = 1;

    struct SavedCursor {
        int row = 0;
        int column = 0;
        TermCell attributes;
        bool wrapPending = false;
    };
    struct Buffer {
        std::vector<TermLine> lines;
        SavedCursor saved;
    };

    Buffer& buffer() { return buffers_[static_cast<std::size_t>(active_)]; }
    const Buffer& buffer() const { return buffers_[static_cast<std::size_t>(active_)]; }
    TermLine& currentLine() { return buffer().lines[static_cast<std::size_t>(cursorRow_)]; }

    void consume(char32_t ch);
    void ground(char32_t ch);
    void control(char32_t ch);
    void escape(char32_t ch);
    void csi(char32_t ch);
    void osc(char32_t ch);
    void finishOsc();
    void askAttention(const QString& text);

    void dispatchCsi(char32_t final);
    bool dispatchCursorCsi(char32_t final);
    bool dispatchEditCsi(char32_t final);
    void dispatchReportCsi(char32_t final);
    void setPrivateModes(bool enable);
    void setPrivateMode(int mode, bool enable);
    bool setMouseMode(int mode, bool enable);
    void resetMouseModes();
    void softReset();
    void selectGraphicRendition();
    int extendedColor(std::size_t& index, TermColor* color) const;
    void pushParam();
    int arg(std::size_t index, int fallback) const;

    void print(char32_t ch);
    void putCell(int row, int column, char32_t ch, int width);
    void clearWideNeighbours(TermLine& line, int column);
    void lineFeed();
    void reverseIndex();
    void tab(int count);
    void moveCursor(int row, int column);
    void saveCursor();
    void restoreCursor();
    void switchScreen(bool alternate, bool saveAndClear);
    void reset();

    TermCell blankCell() const;
    TermLine blankLine() const;
    void eraseCells(int row, int from, int to);
    void eraseInDisplay(int mode);
    void eraseInLine(int mode);
    void insertCells(int count);
    void deleteCells(int count);
    void scrollUp(int top, int bottom, int count);
    void scrollDown(int top, int bottom, int count);
    void pushHistory(TermLine line);
    void appendHistory(std::shared_ptr<const TermLine> line);
    void resizeLines(std::vector<TermLine>& lines, int columns) const;
    void resizeRows(int rows);
    void reflowPrimary(int rows);
    std::vector<std::shared_ptr<const TermLine>> takeReflowSource(int cursorRow);
    int placeReflowed(std::vector<std::shared_ptr<const TermLine>> lines, int cursorLine, int rows);

    void markDirty(int row);
    void markAllDirty() { dirty_.full = true; }

    int columns_;
    int rows_;
    int scrollbackLimit_;
    std::array<Buffer, 2> buffers_;
    int active_ = kPrimary;
    // 畫面的快照只共用已經不變的回捲行，避免每次重畫都複製整段輸出。
    // Snapshots share immutable scrollback lines so one repaint never copies the entire transcript.
    std::deque<std::shared_ptr<const TermLine>> history_;
    std::size_t historyCells_ = 0;
    qint64 dropped_ = 0;

    int cursorRow_ = 0;
    int cursorColumn_ = 0;
    bool wrapPending_ = false;
    int scrollTop_ = 0;
    int scrollBottom_ = 0;
    TermCell attributes_;

    bool cursorVisible_ = true;
    bool autowrap_ = true;
    bool bracketedPaste_ = false;
    bool applicationCursorKeys_ = false;
    bool focusReporting_ = false;
    bool alternateScroll_ = true;
    MouseTracking mouseTracking_ = MouseTracking::Off;
    MouseEncoding mouseEncoding_ = MouseEncoding::Default;
    quint64 layoutGeneration_ = 0;

    State state_ = State::Ground;
    char16_t pendingHigh_ = 0;
    std::vector<int> params_;
    int currentParam_ = -1;
    char32_t privateMarker_ = 0;
    char32_t intermediate_ = 0;
    QString oscBuffer_;

    QString title_;
    bool titleChanged_ = false;
    int attentionCount_ = 0;
    QString attentionText_;
    QString replies_;
    DirtyRegion dirty_;
};

}  // namespace je
