#pragma once

#include <QHash>
#include <QList>
#include <QString>

#include <atomic>
#include <functional>
#include <optional>

namespace je {

/// 一個 .editorconfig 檔的一節：萬用字元與屬性（名稱小寫）。
/// One section of an .editorconfig file: its glob and its properties (names in lower case).
struct EditorConfigSection {
    QString glob;
    QList<std::pair<QString, QString>> properties;
};

struct EditorConfigFile {
    bool root = false;
    QList<EditorConfigSection> sections;
};

/// 解析 .editorconfig（INI 風格；# 與 ; 開頭是註解）/ Parse an .editorconfig (INI style; # and ; start comments).
EditorConfigFile parseEditorConfig(const QString& text);

/// EditorConfig 的萬用字元是否符合一個相對於該 .editorconfig 資料夾的路徑（以 / 分隔）。
/// 沒有 / 的樣式比對任何深度的檔名；有 / 的樣式相對於該資料夾。支援 * ** ? [..] [!..] {a,b} {1..3} 與 \ 跳脫。
/// Whether an EditorConfig glob matches a path relative to that .editorconfig's folder ('/'-separated).
/// A pattern without / matches a file name at any depth; one with / is relative to the folder.
/// Supports * ** ? [..] [!..] {a,b} {1..3} and \ escapes.
bool editorConfigGlobMatches(const QString& glob, const QString& relativePath);

/// 讀檔函式：讀不到時回傳空值 / Reads a file; nothing when it cannot be read.
using ConfigReader = std::function<std::optional<QString>(const QString& path)>;

/// 一個檔案最後生效的屬性：從檔案所在資料夾往上找 .editorconfig，到 root = true 為止；越近的越優先。
/// The properties that apply to a file: .editorconfig files from its folder upwards until root = true;
/// nearer files win.
QHash<QString, QString> resolveEditorConfig(const QString& filePath, const ConfigReader& read,
                                             const std::atomic_bool* cancel = nullptr);

/// 編輯器要用的設定；沒有指定的項目保持空值，沿用使用者的設定。
/// The settings an editor uses; anything left unspecified stays empty and the user's settings apply.
struct EditorConfigRules {
    std::optional<bool> useTabs;
    int indentSize = 0;
    int tabWidth = 0;
    /// "\n"、"\r\n" 或 "\r" / "\n", "\r\n" or "\r".
    QString lineSeparator;
    /// 與 core/TextEncodings 的名稱一致，例如 "UTF-8"、"UTF-8 BOM" / Named as in core/TextEncodings.
    QString encoding;
    std::optional<bool> trimTrailingWhitespace;
    std::optional<bool> insertFinalNewline;
    int maxLineLength = 0;

    bool isEmpty() const;
};

EditorConfigRules editorConfigRules(const QHash<QString, QString>& properties);
EditorConfigRules readEditorConfig(const QString& filePath, const std::atomic_bool* cancel = nullptr);

}  // namespace je
