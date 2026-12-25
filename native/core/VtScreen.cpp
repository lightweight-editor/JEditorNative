#include "core/VtScreen.h"

#include "core/TerminalReflow.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace je {

namespace {

constexpr char32_t kEscape = 0x1B;
constexpr char32_t kBell = 0x07;
constexpr char32_t kDelete = 0x7F;
constexpr char32_t kCancel = 0x18;
constexpr char32_t kSubstitute = 0x1A;
constexpr char32_t kFirstC1 = 0x80;
constexpr char32_t kLastC1 = 0x9F;
constexpr int kTabWidth = 8;
// 寬終端機的每行可能超過一千格，回捲記憶體也要限制。
// A wide terminal can hold over a thousand cells per line. Bound cell storage in addition to line count.
constexpr std::size_t kHistoryCells = 8 * 1024 * 1024 / sizeof(TermCell);
constexpr int kMaxParams = 32;
constexpr int kMaxParamValue = 65535;
constexpr int kMaxOscLength = 4096;
constexpr int kDecimalBase = 10;

// 私有模式編號（xterm）/ Private mode numbers (xterm).
constexpr int kModeCursorKeys = 1;
constexpr int kModeAutowrap = 7;
constexpr int kModeMouseX10 = 9;
constexpr int kModeCursorVisible = 25;
constexpr int kModeAltScreen = 47;
constexpr int kModeMousePress = 1000;
constexpr int kModeMouseButtonMotion = 1002;
constexpr int kModeMouseAnyMotion = 1003;
constexpr int kModeFocusReporting = 1004;
constexpr int kModeMouseSgr = 1006;
constexpr int kModeAlternateScroll = 1007;
constexpr int kModeMouseUrxvt = 1015;
constexpr int kModeAltScreenClear = 1047;
constexpr int kModeAltScreenSave = 1049;
constexpr int kModeBracketedPaste = 2004;

// SGR 參數 / SGR parameters.
constexpr int kSgrReset = 0;
constexpr int kSgrBold = 1;
constexpr int kSgrItalic = 3;
constexpr int kSgrUnderline = 4;
constexpr int kSgrInverse = 7;
constexpr int kSgrNormalIntensity = 22;
constexpr int kSgrNoItalic = 23;
constexpr int kSgrNoUnderline = 24;
constexpr int kSgrNoInverse = 27;
constexpr int kSgrForeground = 30;
constexpr int kSgrForegroundExtended = 38;
constexpr int kSgrForegroundDefault = 39;
constexpr int kSgrBackground = 40;
constexpr int kSgrBackgroundExtended = 48;
constexpr int kSgrBackgroundDefault = 49;
constexpr int kSgrBrightForeground = 90;
constexpr int kSgrBrightBackground = 100;
constexpr int kBasicColors = 8;
constexpr int kColorRangeEnd = 7;
constexpr int kExtendedIndexed = 5;
constexpr int kExtendedRgb = 2;

// 東亞寬字元與常見表情符號的範圍（依 Unicode EastAsianWidth 的 W/F 簡化）
// Ranges of East Asian wide characters and common emoji (a simplification of EastAsianWidth W/F).
struct CodeRange {
    char32_t first;
    char32_t last;
};
constexpr CodeRange kWideRanges[] = {
    {0x1100, 0x115F},   {0x231A, 0x231B},   {0x2329, 0x232A},   {0x23E9, 0x23EC},   {0x23F0, 0x23F0},
    {0x23F3, 0x23F3},   {0x25FD, 0x25FE},   {0x2614, 0x2615},   {0x2648, 0x2653},   {0x267F, 0x267F},
    {0x2693, 0x2693},   {0x26A1, 0x26A1},   {0x26AA, 0x26AB},   {0x26BD, 0x26BE},   {0x26C4, 0x26C5},
    {0x26CE, 0x26CE},   {0x26D4, 0x26D4},   {0x26EA, 0x26EA},   {0x26F2, 0x26F3},   {0x26F5, 0x26F5},
    {0x26FA, 0x26FA},   {0x26FD, 0x26FD},   {0x2705, 0x2705},   {0x270A, 0x270B},   {0x2728, 0x2728},
    {0x274C, 0x274C},   {0x274E, 0x274E},   {0x2753, 0x2755},   {0x2757, 0x2757},   {0x2795, 0x2797},
    {0x27B0, 0x27B0},   {0x27BF, 0x27BF},   {0x2B1B, 0x2B1C},   {0x2B50, 0x2B50},   {0x2B55, 0x2B55},
    {0x2E80, 0x303E},   {0x3041, 0x33FF},   {0x3400, 0x4DBF},   {0x4E00, 0x9FFF},   {0xA000, 0xA4CF},
    {0xA960, 0xA97F},   {0xAC00, 0xD7A3},   {0xF900, 0xFAFF},   {0xFE10, 0xFE19},   {0xFE30, 0xFE6F},
    {0xFF00, 0xFF60},   {0xFFE0, 0xFFE6},   {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E},
    {0x1F191, 0x1F19A}, {0x1F200, 0x1F251}, {0x1F300, 0x1F64F}, {0x1F680, 0x1F6FF}, {0x1F900, 0x1F9FF},
    {0x1FA70, 0x1FAFF}, {0x20000, 0x2FFFD}, {0x30000, 0x3FFFD},
};
constexpr CodeRange kZeroWidthRanges[] = {
    {0x0300, 0x036F}, {0x200B, 0x200F}, {0x20D0, 0x20FF}, {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0xE0100, 0xE01EF},
};

template <std::size_t N>
bool inRanges(const CodeRange (&ranges)[N], char32_t ch) {
    // 範圍依起點排序，二分搜尋 / Ranges are sorted by start, so binary search works.
    const auto* it = std::upper_bound(std::begin(ranges), std::end(ranges), ch,
                                      [](char32_t value, const CodeRange& range) { return value < range.first; });
    return it != std::begin(ranges) && ch <= std::prev(it)->last;
}

bool isBlank(const TermCell& cell) {
    return cell.ch == U' ' && cell.flags == 0 && cell.bg == TermColor{};
}

bool isBlankLine(const TermLine& line) {
    return !line.wrapped && std::all_of(line.cells.begin(), line.cells.end(), isBlank);
}

QString cellText(char32_t ch) {
    return QString::fromUcs4(&ch, 1);
}

}  // namespace

TermColor TermColor::fromIndex(int index) {
    return {(static_cast<quint32>(Kind::Indexed) << kKindShift) | (static_cast<quint32>(index) & kIndexMask)};
}

TermColor TermColor::fromRgb(int red, int green, int blue) {
    constexpr int kRedShift = 16;
    constexpr int kGreenShift = 8;
    const quint32 value = ((static_cast<quint32>(red) & kIndexMask) << kRedShift)
                          | ((static_cast<quint32>(green) & kIndexMask) << kGreenShift)
                          | (static_cast<quint32>(blue) & kIndexMask);
    return {(static_cast<quint32>(Kind::Rgb) << kKindShift) | value};
}

int terminalCharWidth(char32_t ch) {
    if (inRanges(kZeroWidthRanges, ch)) {
        return 0;
    }
    return inRanges(kWideRanges, ch) ? 2 : 1;
}

VtScreen::VtScreen(int columns, int rows, int scrollbackLimit)
    : columns_(std::max(1, columns)), rows_(std::max(1, rows)), scrollbackLimit_(std::max(0, scrollbackLimit)) {
    for (Buffer& each : buffers_) {
        each.lines.assign(static_cast<std::size_t>(rows_), blankLine());
    }
    scrollBottom_ = rows_ - 1;
    markAllDirty();
}

const TermLine& VtScreen::line(int index) const {
    // 負數索引（例如選取點落在已丟棄的回捲行）不能拿去索引回捲 / A negative index (a dropped line) must not index history.
    if (index >= 0 && index < historySize()) {
        return *history_[static_cast<std::size_t>(index)];
    }
    return buffer().lines[static_cast<std::size_t>(std::clamp(index - historySize(), 0, rows_ - 1))];
}

QString VtScreen::lineText(int index) const {
    return text(index, 0, index, columns_);
}

QString VtScreen::text(int fromLine, int fromColumn, int toLine, int toColumn) const {
    QString result;
    const int last = std::min(toLine, lineCount() - 1);
    for (int index = std::max(0, fromLine); index <= last; ++index) {
        const TermLine& current = line(index);
        const int start = index == fromLine ? fromColumn : 0;
        const int end = std::min(index == toLine ? toColumn : static_cast<int>(current.cells.size()),
                                 static_cast<int>(current.cells.size()));
        QString part;
        for (int column = std::max(0, start); column < end; ++column) {
            const TermCell& cell = current.cells[static_cast<std::size_t>(column)];
            if ((cell.flags & (kCellWideTail | kCellWrapPad)) == 0) {
                part += cellText(cell.ch);
            }
        }
        // 自動換行的行接著下一行，不加換行也不去尾端空白
        // A wrapped line runs on into the next: no line break and no trimming.
        const bool continues = current.wrapped && index < toLine;
        if (!continues) {
            while (part.endsWith(u' ')) {
                part.chop(1);
            }
        }
        result += part;
        if (index < last && !continues) {
            result += u'\n';
        }
    }
    return result;
}

QString VtScreen::takeReplies() {
    return std::exchange(replies_, QString());
}

DirtyRegion VtScreen::takeDirty() {
    return std::exchange(dirty_, DirtyRegion{});
}

bool VtScreen::takeTitleChanged() {
    return std::exchange(titleChanged_, false);
}

void VtScreen::markDirty(int row) {
    dirty_.first = dirty_.first < 0 ? row : std::min(dirty_.first, row);
    dirty_.last = std::max(dirty_.last, row);
}

// ---- 解析 / Parsing ----

void VtScreen::feed(QStringView text) {
    for (const QChar unit : text) {
        const char16_t code = unit.unicode();
        if (QChar::isHighSurrogate(code)) {
            pendingHigh_ = code;
            continue;
        }
        char32_t ch = code;
        if (QChar::isLowSurrogate(code)) {
            if (pendingHigh_ == 0) {
                continue;
            }
            ch = QChar::surrogateToUcs4(pendingHigh_, code);
        }
        pendingHigh_ = 0;
        consume(ch);
    }
}

void VtScreen::consume(char32_t ch) {
    switch (state_) {
    case State::Ground:
        ground(ch);
        break;
    case State::Escape:
        escape(ch);
        break;
    case State::Csi:
        csi(ch);
        break;
    case State::Osc:
    case State::OscEscape:
        osc(ch);
        break;
    case State::IgnoreString:
        state_ = ch == kEscape ? State::IgnoreStringEscape : State::IgnoreString;
        break;
    case State::IgnoreStringEscape:
        state_ = ch == u'\\' ? State::Ground : State::IgnoreString;
        break;
    case State::SkipOne:
        state_ = State::Ground;
        break;
    }
}

void VtScreen::ground(char32_t ch) {
    if (ch < 0x20 || ch == kDelete) {
        control(ch);
    } else if (ch < kFirstC1 || ch > kLastC1) {
        print(ch);
    }
}

void VtScreen::control(char32_t ch) {
    switch (ch) {
    case kEscape:
        state_ = State::Escape;
        break;
    case u'\r':
        cursorColumn_ = 0;
        wrapPending_ = false;
        break;
    case u'\n':
    case u'\v':
    case u'\f':
        lineFeed();
        break;
    case u'\b':
        cursorColumn_ = std::max(0, cursorColumn_ - 1);
        wrapPending_ = false;
        break;
    case u'\t':
        tab(1);
        break;
    case kCancel:
    case kSubstitute:
        state_ = State::Ground;
        break;
    case kBell:
        askAttention({});
        break;
    default:
        break;  // 移位字元等一律忽略 / Shift in/out and the rest are ignored.
    }
}

void VtScreen::escape(char32_t ch) {
    state_ = State::Ground;
    switch (ch) {
    case u'[':
        params_.clear();
        currentParam_ = -1;
        privateMarker_ = 0;
        intermediate_ = 0;
        state_ = State::Csi;
        break;
    case u']':
        oscBuffer_.clear();
        state_ = State::Osc;
        break;
    case u'P':
    case u'X':
    case u'^':
    case u'_':
        state_ = State::IgnoreString;
        break;
    case u'(':
    case u')':
    case u'*':
    case u'+':
    case u'-':
    case u'.':
    case u'/':
    case u'#':
    case u' ':
    case u'%':
        state_ = State::SkipOne;  // 字元集與類似指令還帶一個字元 / Charset and similar take one more character.
        break;
    case u'7':
        saveCursor();
        break;
    case u'8':
        restoreCursor();
        break;
    case u'D':
        lineFeed();
        break;
    case u'E':
        cursorColumn_ = 0;
        lineFeed();
        break;
    case u'M':
        reverseIndex();
        break;
    case u'c':
        reset();
        break;
    default:
        if (ch < 0x20) {
            control(ch);
        }
        break;
    }
}

void VtScreen::csi(char32_t ch) {
    if (ch >= u'0' && ch <= u'9') {
        const int digit = static_cast<int>(ch - u'0');
        currentParam_ = std::min(kMaxParamValue, std::max(0, currentParam_) * kDecimalBase + digit);
    } else if (ch == u';' || ch == u':') {
        pushParam();
    } else if (ch >= u'<' && ch <= u'?') {
        privateMarker_ = ch;
    } else if (ch >= 0x20 && ch <= 0x2F) {
        intermediate_ = ch;
    } else if (ch >= 0x40 && ch <= 0x7E) {
        pushParam();
        state_ = State::Ground;
        dispatchCsi(ch);
    } else if (ch == kEscape) {
        state_ = State::Escape;
    } else if (ch < 0x20) {
        control(ch);
    } else {
        state_ = State::Ground;
    }
}

void VtScreen::pushParam() {
    if (static_cast<int>(params_.size()) < kMaxParams) {
        params_.push_back(currentParam_);
    }
    currentParam_ = -1;
}

int VtScreen::arg(std::size_t index, int fallback) const {
    // 省略或 0 都代表預設值 / Omitted or zero both mean the default.
    return index < params_.size() && params_[index] > 0 ? params_[index] : fallback;
}

void VtScreen::osc(char32_t ch) {
    if (state_ == State::OscEscape) {
        // ESC \ 是字串結束；其他 ESC 開頭的序列也視為結束
        // ESC \ terminates the string; any other escape ends it as well.
        finishOsc();
        state_ = State::Ground;
        if (ch != u'\\') {
            escape(ch);
        }
        return;
    }
    if (ch == kBell) {
        finishOsc();
        state_ = State::Ground;
    } else if (ch == kEscape) {
        state_ = State::OscEscape;
    } else if (oscBuffer_.size() < kMaxOscLength) {
        oscBuffer_ += cellText(ch);
    }
}

void VtScreen::finishOsc() {
    const qsizetype separator = oscBuffer_.indexOf(u';');
    const QString command = oscBuffer_.left(separator);
    // 0 與 2 設定視窗標題；超連結、殼層整合等其他 OSC 都忽略
    // 0 and 2 set the window title; hyperlinks, shell integration and other OSCs are ignored.
    if (separator > 0 && (command == u"0" || command == u"2")) {
        const QString title = oscBuffer_.mid(separator + 1);
        if (title != title_) {
            title_ = title;
            titleChanged_ = true;
        }
    } else if (command == u"9" && separator > 0) {
        // 「9;數字;…」是進度與目前資料夾，不是通知 / "9;number;…" is progress or the current folder, not a notification.
        const QString text = oscBuffer_.mid(separator + 1);
        const QString first = text.section(u';', 0, 0);
        if (!text.isEmpty() && (first == text || !std::all_of(first.cbegin(), first.cend(), [](QChar ch) { return ch.isDigit(); }))) {
            askAttention(text);
        }
    } else if (command == u"777" && oscBuffer_.startsWith(u"777;notify;")) {
        askAttention(oscBuffer_.section(u';', 2).replace(u';', QStringLiteral(": ")));
    }
    oscBuffer_.clear();
}

void VtScreen::askAttention(const QString& text) {
    ++attentionCount_;
    attentionText_ = text;
}

// ---- CSI 指令 / CSI commands ----

void VtScreen::dispatchCsi(char32_t final) {
    if (privateMarker_ == u'?') {
        if (final == u'h' || final == u'l') {
            setPrivateModes(final == u'h');
        }
        return;
    }
    if (privateMarker_ == u'>') {
        if (final == u'c') {
            replies_ += QStringLiteral("\x1b[>0;10;1c");
        }
        return;
    }
    if (privateMarker_ == 0 && intermediate_ == u'!' && final == u'p') {
        softReset();
        return;
    }
    if (privateMarker_ != 0 || intermediate_ != 0) {
        return;
    }
    if (!dispatchCursorCsi(final) && !dispatchEditCsi(final)) {
        dispatchReportCsi(final);
    }
}

bool VtScreen::dispatchCursorCsi(char32_t final) {
    const int count = arg(0, 1);
    // 上下移動停在捲動區邊界（游標在區內時）/ Vertical moves stop at the scroll margins when inside them.
    const int top = cursorRow_ >= scrollTop_ ? scrollTop_ : 0;
    const int bottom = cursorRow_ <= scrollBottom_ ? scrollBottom_ : rows_ - 1;
    switch (final) {
    case u'A':
        moveCursor(std::max(top, cursorRow_ - count), cursorColumn_);
        return true;
    case u'B':
        moveCursor(std::min(bottom, cursorRow_ + count), cursorColumn_);
        return true;
    case u'C':
        moveCursor(cursorRow_, cursorColumn_ + count);
        return true;
    case u'D':
        moveCursor(cursorRow_, cursorColumn_ - count);
        return true;
    case u'E':
        moveCursor(std::min(bottom, cursorRow_ + count), 0);
        return true;
    case u'F':
        moveCursor(std::max(top, cursorRow_ - count), 0);
        return true;
    case u'G':
    case u'`':
        moveCursor(cursorRow_, count - 1);
        return true;
    case u'd':
        moveCursor(count - 1, cursorColumn_);
        return true;
    case u'H':
    case u'f':
        moveCursor(arg(0, 1) - 1, arg(1, 1) - 1);
        return true;
    case u's':
        saveCursor();
        return true;
    case u'u':
        restoreCursor();
        return true;
    case u'Z':
        moveCursor(cursorRow_, std::max(0, ((cursorColumn_ - 1) / kTabWidth - (count - 1)) * kTabWidth));
        return true;
    default:
        return false;
    }
}

bool VtScreen::dispatchEditCsi(char32_t final) {
    const int count = arg(0, 1);
    const bool insideRegion = cursorRow_ >= scrollTop_ && cursorRow_ <= scrollBottom_;
    switch (final) {
    case u'J':
        eraseInDisplay(arg(0, 0));
        return true;
    case u'K':
        eraseInLine(arg(0, 0));
        return true;
    case u'@':
        insertCells(count);
        return true;
    case u'P':
        deleteCells(count);
        return true;
    case u'X':
        eraseCells(cursorRow_, cursorColumn_, std::min(columns_, cursorColumn_ + count));
        return true;
    case u'L':
        if (insideRegion) {
            scrollDown(cursorRow_, scrollBottom_, count);
        }
        return true;
    case u'M':
        if (insideRegion) {
            scrollUp(cursorRow_, scrollBottom_, count);
        }
        return true;
    case u'S':
        scrollUp(scrollTop_, scrollBottom_, count);
        return true;
    case u'T':
        scrollDown(scrollTop_, scrollBottom_, count);
        return true;
    case u'm':
        selectGraphicRendition();
        return true;
    default:
        return false;
    }
}

void VtScreen::dispatchReportCsi(char32_t final) {
    constexpr int kStatusReport = 5;
    constexpr int kCursorReport = 6;
    if (final == u'r') {
        const int top = arg(0, 1) - 1;
        const int bottom = std::min(rows_, arg(1, rows_)) - 1;
        if (top < bottom) {
            scrollTop_ = top;
            scrollBottom_ = bottom;
            moveCursor(0, 0);
        }
    } else if (final == u'n' && arg(0, 0) == kStatusReport) {
        replies_ += QStringLiteral("\x1b[0n");
    } else if (final == u'n' && arg(0, 0) == kCursorReport) {
        replies_ += QStringLiteral("\x1b[%1;%2R").arg(cursorRow_ + 1).arg(cursorColumn_ + 1);
    } else if (final == u'c' && arg(0, 0) == 0) {
        replies_ += QStringLiteral("\x1b[?1;2c");
    }
}

void VtScreen::setPrivateModes(bool enable) {
    for (const int mode : params_) {
        setPrivateMode(mode, enable);
    }
}

void VtScreen::setPrivateMode(int mode, bool enable) {
    if (setMouseMode(mode, enable)) {
        return;
    }
    switch (mode) {
    case kModeCursorKeys:
        applicationCursorKeys_ = enable;
        break;
    case kModeAutowrap:
        autowrap_ = enable;
        break;
    case kModeCursorVisible:
        cursorVisible_ = enable;
        markDirty(cursorRow_);
        break;
    case kModeAltScreen:
    case kModeAltScreenClear:
        switchScreen(enable, false);
        break;
    case kModeAltScreenSave:
        switchScreen(enable, true);
        break;
    case kModeBracketedPaste:
        bracketedPaste_ = enable;
        break;
    case kModeFocusReporting:
        focusReporting_ = enable;
        break;
    default:
        break;
    }
}

bool VtScreen::setMouseMode(int mode, bool enable) {
    // xterm 的滑鼠模式互斥：開一個取代前一個，關掉任何一個就全關；編碼也一樣。
    // 1005（UTF-8 座標）不支援，當成未知模式忽略，程式會退回預設編碼或 SGR。
    // xterm's mouse modes are exclusive: setting one replaces the last and resetting any turns reporting
    // off; encodings work the same way. 1005 (UTF-8 coordinates) is unsupported and ignored as unknown,
    // so programs fall back to the default encoding or SGR.
    const auto track = [this, enable](MouseTracking tracking) {
        mouseTracking_ = enable ? tracking : MouseTracking::Off;
    };
    switch (mode) {
    case kModeMouseX10:
        track(MouseTracking::X10);
        return true;
    case kModeMousePress:
        track(MouseTracking::Press);
        return true;
    case kModeMouseButtonMotion:
        track(MouseTracking::ButtonMotion);
        return true;
    case kModeMouseAnyMotion:
        track(MouseTracking::AnyMotion);
        return true;
    case kModeMouseSgr:
        mouseEncoding_ = enable ? MouseEncoding::Sgr : MouseEncoding::Default;
        return true;
    case kModeMouseUrxvt:
        mouseEncoding_ = enable ? MouseEncoding::Urxvt : MouseEncoding::Default;
        return true;
    case kModeAlternateScroll:
        alternateScroll_ = enable;
        return true;
    default:
        return false;
    }
}

void VtScreen::resetMouseModes() {
    mouseTracking_ = MouseTracking::Off;
    mouseEncoding_ = MouseEncoding::Default;
    alternateScroll_ = true;
    focusReporting_ = false;
}

void VtScreen::softReset() {
    // DECSTR：屬性、捲動區、游標鍵與滑鼠模式回到預設，畫面內容不動
    // DECSTR: attributes, margins, cursor keys and mouse modes return to their defaults; the text stays.
    attributes_ = TermCell{};
    cursorVisible_ = true;
    applicationCursorKeys_ = false;
    scrollTop_ = 0;
    scrollBottom_ = rows_ - 1;
    buffer().saved = SavedCursor{};
    resetMouseModes();
    markDirty(cursorRow_);
}

void VtScreen::selectGraphicRendition() {
    for (std::size_t index = 0; index < params_.size(); ++index) {
        const int code = std::max(0, params_[index]);
        if (code == kSgrReset) {
            attributes_ = TermCell{};
        } else if (code == kSgrBold) {
            attributes_.flags |= kCellBold;
        } else if (code == kSgrItalic) {
            attributes_.flags |= kCellItalic;
        } else if (code == kSgrUnderline) {
            attributes_.flags |= kCellUnderline;
        } else if (code == kSgrInverse) {
            attributes_.flags |= kCellInverse;
        } else if (code == kSgrNormalIntensity) {
            attributes_.flags &= static_cast<quint8>(~kCellBold);
        } else if (code == kSgrNoItalic) {
            attributes_.flags &= static_cast<quint8>(~kCellItalic);
        } else if (code == kSgrNoUnderline) {
            attributes_.flags &= static_cast<quint8>(~kCellUnderline);
        } else if (code == kSgrNoInverse) {
            attributes_.flags &= static_cast<quint8>(~kCellInverse);
        } else if (code >= kSgrForeground && code <= kSgrForeground + kColorRangeEnd) {
            attributes_.fg = TermColor::fromIndex(code - kSgrForeground);
        } else if (code >= kSgrBackground && code <= kSgrBackground + kColorRangeEnd) {
            attributes_.bg = TermColor::fromIndex(code - kSgrBackground);
        } else if (code >= kSgrBrightForeground && code <= kSgrBrightForeground + kColorRangeEnd) {
            attributes_.fg = TermColor::fromIndex(code - kSgrBrightForeground + kBasicColors);
        } else if (code >= kSgrBrightBackground && code <= kSgrBrightBackground + kColorRangeEnd) {
            attributes_.bg = TermColor::fromIndex(code - kSgrBrightBackground + kBasicColors);
        } else if (code == kSgrForegroundDefault) {
            attributes_.fg = TermColor{};
        } else if (code == kSgrBackgroundDefault) {
            attributes_.bg = TermColor{};
        } else if (code == kSgrForegroundExtended || code == kSgrBackgroundExtended) {
            index += static_cast<std::size_t>(
                extendedColor(index, code == kSgrForegroundExtended ? &attributes_.fg : &attributes_.bg));
        }
    }
}

int VtScreen::extendedColor(std::size_t& index, TermColor* color) const {
    // 38;5;n 是 256 色，38;2;r;g;b 是全彩；回傳用掉了幾個參數
    // 38;5;n is a 256-colour index and 38;2;r;g;b true colour; returns how many parameters were used.
    const auto value = [this](std::size_t at) {
        return at < params_.size() ? std::max(0, params_[at]) : 0;
    };
    const int kind = value(index + 1);
    if (kind == kExtendedIndexed) {
        *color = TermColor::fromIndex(value(index + 2));
        return 2;
    }
    if (kind == kExtendedRgb) {
        constexpr int kRgbParams = 4;
        *color = TermColor::fromRgb(value(index + 2), value(index + 3), value(index + 4));
        return kRgbParams;
    }
    return 1;
}

// ---- 畫面操作 / Screen operations ----

TermCell VtScreen::blankCell() const {
    // 清除時沿用目前的背景色，與 xterm 相同 / Erasing keeps the current background, as xterm does.
    TermCell cell;
    cell.bg = attributes_.bg;
    return cell;
}

TermLine VtScreen::blankLine() const {
    TermLine line;
    line.cells.assign(static_cast<std::size_t>(columns_), blankCell());
    return line;
}

void VtScreen::moveCursor(int row, int column) {
    cursorRow_ = std::clamp(row, 0, rows_ - 1);
    cursorColumn_ = std::clamp(column, 0, columns_ - 1);
    wrapPending_ = false;
}

void VtScreen::clearWideNeighbours(TermLine& line, int column) {
    auto& cells = line.cells;
    const auto at = static_cast<std::size_t>(column);
    // 蓋掉寬字元的一半時，另一半也要清掉，否則會留下半個字
    // Overwriting half of a wide character clears the other half, or half a glyph would remain.
    if ((cells[at].flags & kCellWideTail) != 0 && column > 0) {
        cells[at - 1] = blankCell();
    }
    if ((cells[at].flags & kCellWide) != 0 && at + 1 < cells.size()) {
        cells[at + 1] = blankCell();
    }
}

void VtScreen::putCell(int row, int column, char32_t ch, int width) {
    TermLine& target = buffer().lines[static_cast<std::size_t>(row)];
    clearWideNeighbours(target, column);
    TermCell cell = attributes_;
    cell.ch = ch;
    cell.flags &= static_cast<quint8>(~(kCellWide | kCellWideTail));
    if (width == 2) {
        clearWideNeighbours(target, column + 1);
        cell.flags |= kCellWide;
        TermCell tail = cell;
        tail.ch = 0;
        tail.flags = static_cast<quint8>((cell.flags & ~kCellWide) | kCellWideTail);
        target.cells[static_cast<std::size_t>(column) + 1] = tail;
    }
    target.cells[static_cast<std::size_t>(column)] = cell;
    markDirty(row);
}

void VtScreen::print(char32_t ch) {
    int width = terminalCharWidth(ch);
    if (width == 0) {
        return;  // 組合字元不另佔格子 / Combining marks take no cell of their own.
    }
    if (columns_ < 2) {
        width = 1;
    }
    if (wrapPending_ && autowrap_) {
        currentLine().wrapped = true;
        cursorColumn_ = 0;
        lineFeed();
    }
    wrapPending_ = false;
    if (width == 2 && cursorColumn_ == columns_ - 1) {
        // 寬字元放不下最後一格：留白並換到下一行 / A wide character that does not fit wraps whole.
        if (!autowrap_) {
            return;
        }
        eraseCells(cursorRow_, cursorColumn_, columns_);
        currentLine().cells[static_cast<std::size_t>(cursorColumn_)].flags |= kCellWrapPad;
        currentLine().wrapped = true;
        cursorColumn_ = 0;
        lineFeed();
    }
    putCell(cursorRow_, cursorColumn_, ch, width);
    cursorColumn_ += width;
    if (cursorColumn_ >= columns_) {
        // 延後換行：停在最後一格，下一個字才換行（xterm 的行為）
        // Deferred wrap: stay on the last cell and wrap with the next character, as xterm does.
        cursorColumn_ = columns_ - 1;
        wrapPending_ = true;
    }
}

void VtScreen::lineFeed() {
    wrapPending_ = false;
    if (cursorRow_ == scrollBottom_) {
        scrollUp(scrollTop_, scrollBottom_, 1);
    } else if (cursorRow_ < rows_ - 1) {
        ++cursorRow_;
    }
}

void VtScreen::reverseIndex() {
    wrapPending_ = false;
    if (cursorRow_ == scrollTop_) {
        scrollDown(scrollTop_, scrollBottom_, 1);
    } else if (cursorRow_ > 0) {
        --cursorRow_;
    }
}

void VtScreen::tab(int count) {
    const int next = (cursorColumn_ / kTabWidth + count) * kTabWidth;
    cursorColumn_ = std::min(columns_ - 1, next);
    wrapPending_ = false;
}

void VtScreen::saveCursor() {
    buffer().saved = {cursorRow_, cursorColumn_, attributes_, wrapPending_};
}

void VtScreen::restoreCursor() {
    const SavedCursor& saved = buffer().saved;
    moveCursor(saved.row, saved.column);
    attributes_ = saved.attributes;
    wrapPending_ = saved.wrapPending;
}

void VtScreen::switchScreen(bool alternate, bool saveAndClear) {
    const int target = alternate ? kAlternate : kPrimary;
    if (target == active_) {
        return;
    }
    if (alternate && saveAndClear) {
        saveCursor();
    }
    active_ = target;
    if (alternate) {
        buffer().lines.assign(static_cast<std::size_t>(rows_), blankLine());
        buffer().saved = buffers_[kPrimary].saved;
    } else if (saveAndClear) {
        restoreCursor();
    }
    scrollTop_ = 0;
    scrollBottom_ = rows_ - 1;
    markAllDirty();
}

void VtScreen::reset() {
    attributes_ = TermCell{};
    active_ = kPrimary;
    for (Buffer& each : buffers_) {
        each.lines.assign(static_cast<std::size_t>(rows_), blankLine());
        each.saved = SavedCursor{};
    }
    cursorRow_ = 0;
    cursorColumn_ = 0;
    wrapPending_ = false;
    scrollTop_ = 0;
    scrollBottom_ = rows_ - 1;
    cursorVisible_ = true;
    autowrap_ = true;
    bracketedPaste_ = false;
    applicationCursorKeys_ = false;
    resetMouseModes();
    markAllDirty();
}

void VtScreen::eraseCells(int row, int from, int to) {
    TermLine& target = buffer().lines[static_cast<std::size_t>(row)];
    from = std::clamp(from, 0, columns_);
    to = std::clamp(to, 0, columns_);
    if (from < to) {
        clearWideNeighbours(target, from);
        clearWideNeighbours(target, to - 1);
    }
    std::fill(target.cells.begin() + from, target.cells.begin() + std::max(from, to), blankCell());
    if (to >= columns_) {
        target.wrapped = false;
    }
    markDirty(row);
}

void VtScreen::eraseInDisplay(int mode) {
    constexpr int kToEnd = 0;
    constexpr int kToStart = 1;
    constexpr int kScrollback = 3;
    if (mode == kToEnd) {
        eraseCells(cursorRow_, cursorColumn_, columns_);
        for (int row = cursorRow_ + 1; row < rows_; ++row) {
            eraseCells(row, 0, columns_);
        }
    } else if (mode == kToStart) {
        for (int row = 0; row < cursorRow_; ++row) {
            eraseCells(row, 0, columns_);
        }
        eraseCells(cursorRow_, 0, cursorColumn_ + 1);
    } else if (mode == kScrollback) {
        dropped_ += static_cast<qint64>(history_.size());
        history_.clear();
        historyCells_ = 0;
        markAllDirty();
    } else {
        for (int row = 0; row < rows_; ++row) {
            eraseCells(row, 0, columns_);
        }
    }
}

void VtScreen::eraseInLine(int mode) {
    constexpr int kToEnd = 0;
    constexpr int kToStart = 1;
    if (mode == kToEnd) {
        eraseCells(cursorRow_, cursorColumn_, columns_);
    } else if (mode == kToStart) {
        eraseCells(cursorRow_, 0, cursorColumn_ + 1);
    } else {
        eraseCells(cursorRow_, 0, columns_);
    }
}

void VtScreen::insertCells(int count) {
    TermLine& target = currentLine();
    auto& cells = target.cells;
    count = std::min(count, columns_ - cursorColumn_);
    const auto at = static_cast<std::size_t>(cursorColumn_);
    // 插在寬字元右半會把它拆開，兩半都清掉；插在左半時整個字一起右移，不能先清掉右半。
    // Inserting at a wide character's right half splits it, so both halves go; at its left half the whole
    // character shifts right and must stay intact.
    if ((cells[at].flags & kCellWideTail) != 0) {
        clearWideNeighbours(target, cursorColumn_);
        cells[at] = blankCell();
    }
    cells.insert(cells.begin() + cursorColumn_, static_cast<std::size_t>(count), blankCell());
    cells.resize(static_cast<std::size_t>(columns_));
    // 被擠出行尾而只剩左半的寬字元 / A wide character pushed half off the end of the line.
    if ((cells.back().flags & kCellWide) != 0) {
        cells.back() = blankCell();
    }
    wrapPending_ = false;
    markDirty(cursorRow_);
}

void VtScreen::deleteCells(int count) {
    auto& cells = currentLine().cells;
    count = std::min(count, columns_ - cursorColumn_);
    clearWideNeighbours(currentLine(), cursorColumn_);
    // 刪除範圍的最後一格若是寬字元左半，右半會被移進來變成孤兒 / A right half left behind would shift in orphaned.
    clearWideNeighbours(currentLine(), cursorColumn_ + count - 1);
    cells.erase(cells.begin() + cursorColumn_, cells.begin() + cursorColumn_ + count);
    cells.resize(static_cast<std::size_t>(columns_), blankCell());
    wrapPending_ = false;
    markDirty(cursorRow_);
}

void VtScreen::scrollUp(int top, int bottom, int count) {
    auto& lines = buffer().lines;
    count = std::min(count, bottom - top + 1);
    // 整個畫面往上捲時，捲出去的行進入回捲；替代畫面與部分捲動區不保留
    // Lines scrolled off a full-screen region go to the scrollback; the alternate screen and
    // partial regions keep nothing.
    const bool keep = top == 0 && active_ == kPrimary;
    for (int i = 0; i < count; ++i) {
        TermLine removed = std::move(lines[static_cast<std::size_t>(top)]);
        lines.erase(lines.begin() + top);
        lines.insert(lines.begin() + bottom, blankLine());
        if (keep) {
            pushHistory(std::move(removed));
        }
    }
    markAllDirty();
}

void VtScreen::scrollDown(int top, int bottom, int count) {
    auto& lines = buffer().lines;
    count = std::min(count, bottom - top + 1);
    for (int i = 0; i < count; ++i) {
        lines.erase(lines.begin() + bottom);
        lines.insert(lines.begin() + top, blankLine());
    }
    markAllDirty();
}

void VtScreen::pushHistory(TermLine line) {
    if (scrollbackLimit_ == 0) {
        return;
    }
    // 回捲行去掉尾端空白格，省下大部分的記憶體 / Trailing blank cells are dropped to save most of the memory.
    if (!line.wrapped) {
        auto& cells = line.cells;
        while (!cells.empty() && isBlank(cells.back())) {
            cells.pop_back();
        }
    }
    line.cells.shrink_to_fit();
    appendHistory(std::make_shared<const TermLine>(std::move(line)));
}

void VtScreen::appendHistory(std::shared_ptr<const TermLine> line) {
    if (scrollbackLimit_ == 0) {
        return;
    }
    historyCells_ += line->cells.size();
    history_.push_back(std::move(line));
    while (static_cast<int>(history_.size()) > scrollbackLimit_ || historyCells_ > kHistoryCells) {
        historyCells_ -= history_.front()->cells.size();
        history_.pop_front();
        ++dropped_;
    }
}

// ---- 改變大小 / Resizing ----

void VtScreen::resizeLines(std::vector<TermLine>& lines, int columns) const {
    TermCell blank;
    for (TermLine& each : lines) {
        each.cells.resize(static_cast<std::size_t>(columns), blank);
        if (!each.cells.empty() && (each.cells.back().flags & kCellWide) != 0) {
            each.cells.back() = blank;  // 被切掉一半的寬字元 / A wide character cut in half.
        }
    }
}

void VtScreen::resizeRows(int rows) {
    auto& lines = buffers_[kPrimary].lines;
    const bool primary = active_ == kPrimary;
    while (static_cast<int>(lines.size()) > rows) {
        // 游標下方的空行先丟；游標上方的行推進回捲 / Rows below the cursor go first; rows above it to the scrollback.
        if (!primary || cursorRow_ < static_cast<int>(lines.size()) - 1) {
            lines.pop_back();
        } else {
            pushHistory(std::move(lines.front()));
            lines.erase(lines.begin());
            --cursorRow_;
        }
    }
    while (static_cast<int>(lines.size()) < rows) {
        // 變高時把回捲的行拉回來，像 xterm 一樣 / Growing pulls lines back from the scrollback, as xterm does.
        if (primary && !history_.empty()) {
            TermLine restored = *history_.back();
            historyCells_ -= restored.cells.size();
            history_.pop_back();
            restored.cells.resize(static_cast<std::size_t>(columns_), TermCell{});
            lines.insert(lines.begin(), std::move(restored));
            ++cursorRow_;
        } else {
            lines.push_back(blankLine());
        }
    }
    buffers_[kAlternate].lines.resize(static_cast<std::size_t>(rows), blankLine());
}

std::vector<std::shared_ptr<const TermLine>> VtScreen::takeReflowSource(int cursorRow) {
    auto& screen = buffers_[kPrimary].lines;
    // 游標下方的空行不排，否則變窄時它們會把上面的內容推進回捲
    // Blank rows below the cursor are left out, or narrowing would push the text above into the scrollback.
    int keep = cursorRow + 1;
    for (int row = static_cast<int>(screen.size()) - 1; row > cursorRow; --row) {
        if (!isBlankLine(screen[static_cast<std::size_t>(row)])) {
            keep = row + 1;
            break;
        }
    }
    std::vector<std::shared_ptr<const TermLine>> source;
    source.reserve(history_.size() + static_cast<std::size_t>(keep));
    source.assign(history_.begin(), history_.end());
    for (int row = 0; row < keep; ++row) {
        source.push_back(std::make_shared<const TermLine>(std::move(screen[static_cast<std::size_t>(row)])));
    }
    return source;
}

int VtScreen::placeReflowed(std::vector<std::shared_ptr<const TermLine>> lines, int cursorLine, int rows) {
    // 畫面盡量貼齊最後一行，但一定要包含游標所在的行
    // The screen ends at the last line when it can, but always holds the cursor's line.
    const int count = static_cast<int>(lines.size());
    const int start = std::clamp(count - rows, std::max(0, cursorLine - rows + 1), cursorLine);
    history_.clear();
    historyCells_ = 0;
    for (int index = 0; index < start; ++index) {
        appendHistory(std::move(lines[static_cast<std::size_t>(index)]));
    }
    auto& screen = buffers_[kPrimary].lines;
    screen.clear();
    for (int index = start; index < std::min(count, start + rows); ++index) {
        TermLine copy = *lines[static_cast<std::size_t>(index)];
        copy.cells.resize(static_cast<std::size_t>(columns_), TermCell{});
        screen.push_back(std::move(copy));
    }
    TermLine blank;
    blank.cells.assign(static_cast<std::size_t>(columns_), TermCell{});
    screen.resize(static_cast<std::size_t>(rows), blank);
    return cursorLine - start;
}

void VtScreen::reflowPrimary(int rows) {
    // 主畫面與回捲依新寬度重新換行；替代畫面不排，程式收到大小變更會自己重畫。
    // The primary screen and scrollback are re-wrapped to the new width; the alternate screen is not,
    // since its program redraws on the size change.
    Buffer& primary = buffers_[kPrimary];
    const bool active = active_ == kPrimary;
    const int row = std::clamp(active ? cursorRow_ : primary.saved.row, 0, rows_ - 1);
    ReflowCursor cursor{historySize() + row, active ? cursorColumn_ : primary.saved.column,
                        active ? wrapPending_ : primary.saved.wrapPending};
    std::vector<std::shared_ptr<const TermLine>> lines = reflowTerminalLines(takeReflowSource(row), columns_, cursor);
    const int newRow = placeReflowed(std::move(lines), cursor.line, rows);
    if (active) {
        cursorRow_ = newRow;
        cursorColumn_ = cursor.column;
        wrapPending_ = cursor.wrapPending;
    } else {
        primary.saved.row = newRow;
        primary.saved.column = cursor.column;
        primary.saved.wrapPending = cursor.wrapPending;
    }
    ++layoutGeneration_;
}

void VtScreen::resize(int columns, int rows) {
    columns = std::max(1, columns);
    rows = std::max(1, rows);
    if (columns == columns_ && rows == rows_) {
        return;
    }
    if (columns != columns_) {
        columns_ = columns;
        reflowPrimary(rows);
        resizeLines(buffers_[kAlternate].lines, columns_);
        buffers_[kAlternate].lines.resize(static_cast<std::size_t>(rows), blankLine());
    } else {
        resizeRows(rows);
    }
    rows_ = rows;
    scrollTop_ = 0;
    scrollBottom_ = rows_ - 1;
    // 停在行尾等著換行的狀態要保留，否則下一個字會蓋掉最後一個字
    // Keep a pending wrap at the end of a line, or the next character would overwrite the last one.
    const bool pending = wrapPending_;
    moveCursor(cursorRow_, cursorColumn_);
    wrapPending_ = pending && cursorColumn_ == columns_ - 1;
    markAllDirty();
}

}  // namespace je
