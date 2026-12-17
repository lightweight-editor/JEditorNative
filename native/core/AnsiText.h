#pragma once

#include <QList>
#include <QString>

namespace je {

/// 一段文字的 ANSI 樣式。顏色：-1 表示預設，0–255 是調色盤索引，kRgbFlag | 0xRRGGBB 是全彩。
/// The ANSI style of a run of text. Colours: -1 is the default, 0–255 a palette index, and
/// kRgbFlag | 0xRRGGBB a true colour.
struct AnsiStyle {
    static constexpr int kRgbFlag = 0x1000000;
    int foreground = -1;
    int background = -1;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool inverse = false;
    friend bool operator==(const AnsiStyle&, const AnsiStyle&) = default;
};

struct AnsiSpan {
    QString text;
    AnsiStyle style;
};

/// 把程式輸出的 ANSI 跳脫序列轉成有樣式的文字段：處理 SGR（顏色、粗體等），其他控制序列丟掉。
/// 序列被切在兩次讀取之間也沒關係，未完成的部分留到下一次。
/// Turns ANSI escape sequences in program output into styled spans: SGR (colours, bold and so on)
/// is applied and every other control sequence dropped. A sequence split across two reads is fine;
/// the unfinished part waits for the next one.
class AnsiParser {
public:
    QList<AnsiSpan> feed(const QString& text);
    void reset();

    /// 256 色調色盤裡某個索引的 RGB / The RGB value of an index in the 256-colour palette.
    static unsigned int paletteRgb(int index);

private:
    void applySgr(const QString& parameters);
    qsizetype consumeEscape(const QString& text, qsizetype start, QList<AnsiSpan>& spans, QString& current);

    AnsiStyle style_;
    QString pending_;
};

}  // namespace je
