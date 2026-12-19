#pragma once

#include <QRegularExpression>
#include <QString>
#include <QStringList>

namespace je {

/// TODO 工具視窗的預設樣式：TODO 與 FIXME，不分大小寫，整個字 / The TODO tool window's default: TODO and FIXME,
/// case-insensitive, whole words.
const QRegularExpression& todoPattern();

/// 使用者自訂的 TODO 字詞（和 PyCharm 的 TODO 樣式一樣），存在設定裡。
/// The user's TODO words, like PyCharm's TODO patterns, kept in the settings.
inline constexpr char kTodoWordsKey[] = "todo/words";
inline constexpr char kTodoCaseSensitiveKey[] = "todo/caseSensitive";
/// 字詞數與長度有上限，組出的正規表示式才不會大到拖慢搜尋 / Words are bounded in count and length so the
/// pattern built from them stays small enough not to slow the search.
inline constexpr int kMaxTodoWords = 32;
inline constexpr int kMaxTodoWordLength = 64;

QStringList defaultTodoWords();
/// 去掉前後空白、空字詞、重複與過長的字詞，最多 kMaxTodoWords 個；全部無效時回到預設。
/// Trims the words and drops empty, repeated and over-long ones, keeping at most kMaxTodoWords; falls
/// back to the defaults when none is left.
QStringList cleanTodoWords(const QStringList& words, bool caseSensitive);
/// 字詞當成字面文字（不是正規表示式），前後不能緊接字母、數字或底線。
/// The words are literal text, not regular expressions, and must not touch a letter, digit or underscore.
QRegularExpression todoPatternFor(const QStringList& words, bool caseSensitive);

/// 這個位置前面是否有註解記號（#、//、/*、* 開頭、<!--、--、;）；簡單判斷，不解析字串。
/// Whether a comment marker (#, //, /*, a leading *, <!--, --, ;) comes before this column; a simple
/// check that does not parse strings.
qsizetype commentStart(QStringView line);
bool isInComment(const QString& line, int column);

}  // namespace je
