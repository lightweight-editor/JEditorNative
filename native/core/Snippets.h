#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

inline constexpr qsizetype kMaxSnippetTrigger = 128;
inline constexpr qsizetype kMaxSnippetBody = 16 * 1024;
inline constexpr qsizetype kMaxExpandedSnippet = 64 * 1024;
inline constexpr qsizetype kMaxSnippetSelection = 32 * 1024;

enum class SnippetMode { Insert, Surround };
SnippetMode snippetMode(const QString& body);

struct SnippetSelection {
    QString text;
    /// 起始行中選取前的原文 / Text before the selection on its first line.
    QString prefix;
    QString indentUnit;
};

/// 一個即時範本（PyCharm 的 Live Template）：在 language 的檔案裡輸入 trigger 後按 Tab 展開。
/// One live template (PyCharm's Live Template): typing trigger in a file of language and pressing
/// Tab expands it.
struct Snippet {
    QString trigger;
    QString description;
    QString body;
    /// 空白表示所有語言 / Empty means every language.
    QString language;
};

/// 展開後的一個欄位：編號（0 是最後的游標位置）與它在展開文字中的所有出現位置（相同編號的會一起改）。
/// One field of an expansion: its number (0 is the final caret) and every place it occurs in the
/// expanded text (fields sharing a number are mirrored).
struct SnippetField {
    int index = 0;
    QList<std::pair<int, int>> ranges;
};

struct SnippetExpansion {
    QString text;
    /// 依跳轉順序：1、2、…，最後是 0 / In jump order: 1, 2, …, then 0.
    QList<SnippetField> fields;
    bool valid() const { return !fields.isEmpty(); }
};

/// 解析範本內容：$1、${2:預設值}、$0；\$ 表示字面的 $。每一行的縮排會加上 indent。
/// Parse a template body: $1, ${2:default}, $0, and \$ for a literal $. indent is added after each
/// line break.
SnippetExpansion expandSnippet(const QString& body, const QString& indent);
SnippetExpansion surroundSnippet(const QString& body, const SnippetSelection& selection);

/// 讀 JSON 範本：[{"trigger", "description", "body"（字串或字串陣列）, "language"}]。
/// Read templates from JSON: [{"trigger", "description", "body" (a string or an array of lines), "language"}].
QList<Snippet> parseSnippets(const QByteArray& json, const QString& defaultLanguage = {});

/// 內建的 Python 範本 / The built-in Python templates.
QList<Snippet> builtInSnippets();
QList<Snippet> builtInSurroundSnippets();

/// 從清單裡找某語言可用的範本 / Pick the templates that apply to a language.
QList<Snippet> snippetsFor(const QList<Snippet>& all, const QString& languageId);

}  // namespace je
