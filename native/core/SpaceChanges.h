#pragma once

#include "core/Comparison.h"
#include "core/GitParse.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// 空白在這種檔案裡的意義；不認得的檔案當成縮排有意義
/// What whitespace means in a kind of file. For an unknown kind, indentation is taken to matter.
enum class SpaceMeaning {
    None,         ///< 只是排版 / Only layout.
    Indentation,  ///< 縮排決定意思，例如 Python / Indentation has a meaning, as in Python.
    Everything,   ///< 每個空白都可能有意義，例如 Markdown / Any space may have one, as in Markdown.
};
SpaceMeaning spaceMeaning(const QString& path);

/// 兩行只差沒有意義的空白：行尾、縮排，和一般程式碼裡空白的寬度。有引號時空白可能在字串裡，就不算。
/// The lines differ only in meaningless space: at the end, in the indentation, and in how wide a gap within code is. With quotes the
/// space may be inside a string, so that does not count.
bool sameButSpace(const QString& before, const QString& after, SpaceMeaning meaning);
/// 這一處只改了沒有意義的空白或空行 / This change touches only meaningless space or blank lines.
bool isSpaceOnly(const QStringList& before, const QStringList& after, const DiffHunk& hunk, SpaceMeaning meaning);

/// 並排顯示的每一列，以及每一處修改佔了哪些列 / The rows of a side-by-side view, and which of them each change takes up.
struct AlignedText {
    QList<SideBySideRow> rows;
    /// baseStart 與 currentStart 都是第一列，兩個 count 都是列數 / Both starts are the first row and both counts the number of rows.
    QList<DiffHunk> hunks;
};
/// 給了 ignoreSpace 時，一處修改裡只差空白的行會對在一起，新加的行才看得出來
/// With ignoreSpace, the lines of a change that differ only in space face each other, so that the lines that are really new stand out.
AlignedText alignTexts(const TextComparison& comparison, std::optional<SpaceMeaning> ignoreSpace);

}  // namespace je
