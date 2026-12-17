#pragma once

#include "core/LspTypes.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>
#include <utility>

namespace je {

/// 檔名是否像測試檔（test_*.py、*_test.py、tests 資料夾裡的檔案）/ Whether a file looks like a test.
bool isTestFile(const QString& path);

/// 原始檔對應的測試檔候選路徑，最可能的在前（同資料夾、專案的 tests、照套件結構的 tests/...）。
/// Candidate test files for a source file, most likely first: the same folder, the project's tests
/// folder, and tests/ mirroring the package structure.
QStringList testFileCandidates(const QString& root, const QString& path);

/// 測試檔對應的被測原始檔候選路徑 / Candidate source files for a test file.
QStringList subjectFileCandidates(const QString& root, const QString& path);

/// 游標旁括號的配對位置；游標旁沒有括號或找不到配對時回傳 -1。
/// The position of the bracket matching the one next to the caret; -1 when there is none.
int matchingBracketPosition(const QString& text, int position);

/// 包住位置的最內層括號對（開、閉的位置）；沒有時回傳空值。
/// The innermost bracket pair around a position (opening and closing index); nothing when none.
std::optional<std::pair<int, int>> enclosingBracketPair(const QString& text, int position);

/// 縮排式語言的程式區塊：包含 line 的那一段縮排較深的連續行（首行、末行）。
/// The code block of an indentation-based language: the run of deeper-indented lines containing line.
std::pair<int, int> indentedBlockLines(const QStringList& lines, int line);

/// Cyclic Expand Word：文件中以游標前文字開頭的字，離游標近的在前、往前找的優先，不重複。
/// Cyclic Expand Word: the document's words starting with the text before the caret, nearest first
/// and earlier ones before later ones, without duplicates.
QStringList wordExpansions(const QString& text, int position);

/// 從 caret 往後（或往前）的下一個診斷；錯誤優先，沒有錯誤才找警告，會繞回開頭。
/// The next diagnostic after (or before) the caret; errors first, warnings only when there are no
/// errors, wrapping around.
std::optional<Diagnostic> nextDiagnostic(const QList<Diagnostic>& diagnostics, const LspPosition& caret, bool forward);

/// 一串排序過的行號中，line 之後（direction > 0）或之前的下一個 / The next line after or before line.
std::optional<int> adjacentLine(const QList<int>& lines, int line, int direction);

/// 檔案路徑由檔案往上到磁碟根的每一層（名稱、完整路徑）/ Each level of a path, from the file up to the root.
QList<std::pair<QString, QString>> pathComponents(const QString& path);

/// 游標後面剩下的文字全是右括號或引號時，Tab 可以跳出去。
/// Tab can jump out when everything after the caret on the line is closing brackets or quotes.
bool canJumpOutOfClosing(const QString& restOfLine);

/// 重新縮排 first 到 last 行：依前一個非空行的縮排，開區塊（: 或括號）就多一層，return 之類的下一行少一層。
/// Re-indent lines first to last from the previous non-empty line: one level deeper after a block
/// opener (a colon or an open bracket), one shallower after return and friends; closing brackets
/// dedent their own line. Returns the new text of those lines.
QStringList autoIndentLines(const QStringList& lines, int first, int last, int indentWidth, bool python);

}  // namespace je
