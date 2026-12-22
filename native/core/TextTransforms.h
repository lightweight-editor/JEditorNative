#pragma once

#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// 編輯器 Text 選單的純文字轉換；每個函式只處理文字，套用與復原交給編輯器。
/// The pure text transforms of the editor's Text menu; each works on text only, and applying them
/// as one undo step is left to the editor.
namespace text {

/// 全小寫時轉大寫，否則轉小寫（PyCharm 的 Toggle Case）/ Upper case unless already all upper (PyCharm's Toggle Case).
QString toggleCase(const QString& text);
/// 把多行接成一行，下一行開頭的空白縮成一個空格 / Join lines, each line's leading whitespace becoming one space.
QString joinLines(const QString& text);
QString sortLines(const QString& text, bool caseSensitive);
/// 自然排序：行裡的數字依數值比較（file2 在 file10 之前），其餘不分大小寫。
/// Natural sort: digit runs compare by value (file2 before file10), the rest case-insensitively.
QString sortLinesNaturally(const QString& text);
/// 自然排序的比較；left 排在 right 之前時回傳負數 / The natural-sort comparison: negative when left sorts first.
int naturalCompare(const QString& left, const QString& right);
QString reverseLines(const QString& text);
QString removeDuplicateLines(const QString& text);
QString removeBlankLines(const QString& text);
QString trimTrailingWhitespace(const QString& text);
/// 行首縮排在 Tab 與空格之間轉換 / Convert leading indentation between tabs and spaces.
QString indentationToSpaces(const QString& text, int tabWidth);
QString indentationToTabs(const QString& text, int tabWidth);

/// 命名風格 / Naming styles.
enum class NamingStyle { Snake, Camel, Pascal, Kebab, UpperSnake };
/// 把識別字拆成小寫單字：fooBar_baz-QUX → foo bar baz qux / Split an identifier into lower-case words.
QStringList identifierWords(const QString& identifier);
QString toNamingStyle(const QString& identifier, NamingStyle style);

QString base64Encode(const QString& text);
std::optional<QString> base64Decode(const QString& text);
QString urlEncode(const QString& text);
QString urlDecode(const QString& text);
QString htmlEscape(const QString& text);
QString htmlUnescape(const QString& text);
/// JSON 字串內容的跳脫與還原（不含外層引號）/ Escape or unescape JSON string content, without the quotes.
QString jsonEscape(const QString& text);
std::optional<QString> jsonUnescape(const QString& text);

/// 整數常值換進位：接受 0x、0b、0o 前綴與十進位 / Convert an integer literal between bases (0x, 0b, 0o or decimal).
std::optional<QString> convertNumberBase(const QString& literal, int base);

/// 游標所在（或緊鄰）的數字加上 delta；回傳新的一行與數字範圍。
/// Add delta to the number at (or touching) a column; returns the new line and the number's range.
struct NumberEdit {
    QString line;
    int start = 0;
    int end = 0;
};
std::optional<NumberEdit> incrementNumberAt(const QString& line, int column, qint64 delta);

/// 依分隔字串對齊多行：每行第一個分隔字串前補空格到同一欄 / Align lines on the first occurrence of a delimiter.
QString alignByDelimiter(const QString& text, const QString& delimiter);

struct TextStatistics {
    int lines = 0;
    int words = 0;
    int characters = 0;
    int nonSpaceCharacters = 0;
};
TextStatistics statistics(const QString& text);

}  // namespace text

}  // namespace je
