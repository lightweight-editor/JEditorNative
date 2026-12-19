#include "core/AnsiText.h"

#include <QStringList>

#include <algorithm>
#include <array>

namespace je {

namespace {

constexpr QChar kEscape = u'\x1b';
constexpr QChar kBell = u'\x07';
constexpr qsizetype kMaxPendingEscape = 4096;
constexpr int kBasicColours = 8;
constexpr int kBrightOffset = 8;
constexpr int kCubeStart = 16;
constexpr int kGreyStart = 232;
constexpr int kCubeSize = 6;
constexpr int kGreyStep = 10;
constexpr int kGreyBase = 8;
constexpr int kCubeStep = 40;
constexpr int kCubeBase = 55;
constexpr int kPaletteSize = 256;
constexpr int kMaxChannel = 255;

// 16 個基本色，取自常見終端機的深色配色 / The 16 basic colours, from a common dark terminal palette.
constexpr std::array<unsigned int, 16> kBasicPalette = {
    0x1e1f22, 0xf75464, 0x5fb865, 0xe0a956, 0x548af7, 0xc77dbb, 0x2aacb8, 0xbcbec4,
    0x6f737a, 0xff6b7a, 0x7ed383, 0xf2c55c, 0x6fa3ff, 0xd99ad0, 0x4fd1dd, 0xffffff,
};

void flush(QList<AnsiSpan>& spans, QString& current, const AnsiStyle& style) {
    if (current.isEmpty()) {
        return;
    }
    if (!spans.isEmpty() && spans.last().style == style) {
        spans.last().text += current;
    } else {
        spans.append({current, style});
    }
    current.clear();
}

// 38;5;n 或 38;2;r;g;b 這類延伸顏色；回傳用掉的參數個數
// An extended colour such as 38;5;n or 38;2;r;g;b; returns how many parameters it used.
int extendedColour(const QStringList& parts, qsizetype at, int* colour) {
    constexpr int kIndexedMode = 5;
    constexpr int kRgbMode = 2;
    constexpr int kRgbParts = 3;
    const int mode = parts.value(at + 1).toInt();
    if (mode == kIndexedMode && at + 2 < parts.size()) {
        // 超出 0–255 的索引不可落入全彩旗標或調色盤之外，當成預設色。
        // An index outside 0–255 must not alias the true-colour flag or overrun the palette: use the default.
        const int index = parts[at + 2].toInt();
        *colour = index >= 0 && index < kPaletteSize ? index : -1;
        return 2;
    }
    if (mode == kRgbMode && at + 1 + kRgbParts < parts.size()) {
        // 每個色版夾在 0–255，負數或過大的值才不會改寫其他色版。
        // Clamp each channel to 0–255 so a negative or oversized value cannot spill into the others.
        const auto channel = [&parts](qsizetype i) { return std::clamp(parts[i].toInt(), 0, kMaxChannel); };
        *colour = AnsiStyle::kRgbFlag | (channel(at + 2) << 16) | (channel(at + 3) << 8) | channel(at + 4);
        return 1 + kRgbParts;
    }
    return 0;
}

}  // namespace

unsigned int AnsiParser::paletteRgb(int index) {
    if (index < 0) {
        return 0;
    }
    if (index < kCubeStart) {
        return kBasicPalette[static_cast<std::size_t>(index)];
    }
    if (index < kGreyStart) {
        const int cube = index - kCubeStart;
        const auto level = [](int value) { return value == 0 ? 0 : kCubeBase + value * kCubeStep; };
        const int red = level(cube / (kCubeSize * kCubeSize));
        const int green = level((cube / kCubeSize) % kCubeSize);
        const int blue = level(cube % kCubeSize);
        return static_cast<unsigned int>((red << 16) | (green << 8) | blue);
    }
    const int grey = kGreyBase + (index - kGreyStart) * kGreyStep;
    return static_cast<unsigned int>((grey << 16) | (grey << 8) | grey);
}

void AnsiParser::reset() {
    style_ = {};
    pending_.clear();
}

void AnsiParser::applySgr(const QString& parameters) {
    const QStringList parts = parameters.isEmpty() ? QStringList{QStringLiteral("0")} : parameters.split(u';');
    for (qsizetype i = 0; i < parts.size(); ++i) {
        const int code = parts[i].toInt();
        if (code == 0) {
            style_ = {};
        } else if (code == 1) {
            style_.bold = true;
        } else if (code == 3) {
            style_.italic = true;
        } else if (code == 4) {
            style_.underline = true;
        } else if (code == 7) {
            style_.inverse = true;
        } else if (code == 22) {
            style_.bold = false;
        } else if (code == 23) {
            style_.italic = false;
        } else if (code == 24) {
            style_.underline = false;
        } else if (code == 27) {
            style_.inverse = false;
        } else if (code >= 30 && code < 30 + kBasicColours) {
            style_.foreground = code - 30;
        } else if (code >= 90 && code < 90 + kBasicColours) {
            style_.foreground = code - 90 + kBrightOffset;
        } else if (code >= 40 && code < 40 + kBasicColours) {
            style_.background = code - 40;
        } else if (code >= 100 && code < 100 + kBasicColours) {
            style_.background = code - 100 + kBrightOffset;
        } else if (code == 39) {
            style_.foreground = -1;
        } else if (code == 49) {
            style_.background = -1;
        } else if (code == 38 || code == 48) {
            int colour = -1;
            i += extendedColour(parts, i, &colour);
            (code == 38 ? style_.foreground : style_.background) = colour;
        }
    }
}

qsizetype AnsiParser::consumeEscape(const QString& text, qsizetype start, QList<AnsiSpan>& spans, QString& current) {
    // 回傳序列結束後的位置；序列還沒收完時回傳 -1
    // Returns the position after the sequence, or -1 when the sequence has not fully arrived.
    if (start + 1 >= text.size()) {
        return -1;
    }
    const QChar kind = text[start + 1];
    if (kind == u'[') {
        for (qsizetype i = start + 2; i < text.size(); ++i) {
            const char16_t ch = text[i].unicode();
            if (ch >= 0x40 && ch <= 0x7e) {
                if (ch == u'm') {
                    flush(spans, current, style_);
                    applySgr(text.mid(start + 2, i - start - 2));
                }
                return i + 1;
            }
        }
        return -1;
    }
    if (kind == u']') {
        // OSC（例如視窗標題）到 BEL 或 ESC \ 為止 / OSC, such as a window title, runs to BEL or ESC \.
        for (qsizetype i = start + 2; i < text.size(); ++i) {
            if (text[i] == kBell) {
                return i + 1;
            }
            if (text[i] == kEscape && i + 1 < text.size() && text[i + 1] == u'\\') {
                return i + 2;
            }
        }
        return -1;
    }
    return start + 2;
}

QList<AnsiSpan> AnsiParser::feed(const QString& input) {
    const QString text = pending_ + input;
    pending_.clear();
    QList<AnsiSpan> spans;
    QString current;
    qsizetype i = 0;
    while (i < text.size()) {
        const qsizetype escape = text.indexOf(kEscape, i);
        if (escape < 0) {
            current += QStringView(text).mid(i);
            break;
        }
        current += QStringView(text).mid(i, escape - i);
        const qsizetype next = consumeEscape(text, escape, spans, current);
        if (next < 0) {
            // 損壞的控制序列不可無限制累積 / Malformed escape sequences must not grow indefinitely.
            if (text.size() - escape <= kMaxPendingEscape) {
                pending_ = text.mid(escape);
            }
            break;
        }
        i = next;
    }
    flush(spans, current, style_);
    return spans;
}

}  // namespace je
