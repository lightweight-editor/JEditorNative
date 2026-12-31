#pragma once

#include "core/PluginRegistry.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// 外掛提供的 Tree-sitter 文法：DLL、匯出函式名稱與高亮查詢檔（皆為絕對路徑）。
/// A Tree-sitter grammar from a plugin: the DLL, the exported function's name and the highlight
/// query file, all as absolute paths.
struct TreeSitterGrammarSpec {
    QString library;
    QString symbol;
    QString highlights;
    bool isEmpty() const { return library.isEmpty() || symbol.isEmpty(); }
};

/// 將相對路徑留到工作執行緒再檢查，以免開檔時走訪磁碟。
/// Keep the relative path so the worker can validate every component at the time of use.
struct TextMateGrammarSpec {
    QString root;
    QString file;
};

/// 一個程式語言的定義，全部來自外掛的 plugin.json。
/// One programming language's definition, all of it from a plugin's plugin.json.
struct LanguageDefinition {
    QString id;
    QString name;
    QString pluginId;
    /// 小寫、不含點 / Lower case, without the dot.
    QStringList extensions;
    /// 完整檔名，小寫，例如 ".gitignore"、"dockerfile" / Whole file names, lower case.
    QStringList filenames;
    QString lineComment;
    QString blockCommentStart;
    QString blockCommentEnd;
    /// 行尾符合這個正規表示式時，下一行多縮排一層 / The next line is indented one step deeper when a line matches.
    QString indentAfter;
    QList<QStringList> servers;
    /// 正規表示式上色規則（RuleHighlighter 的格式）/ Regex highlighting rules, in RuleHighlighter's format.
    QJsonObject highlight;
    TreeSitterGrammarSpec treeSitter;
    TextMateGrammarSpec textMate;
};

/// 從一個外掛的 languages 陣列讀出語言定義 / Read the language definitions of one plugin's languages array.
QList<LanguageDefinition> parseLanguages(const PluginInfo& plugin);

/// 可以向系統登記由編輯器開啟的副檔名：這些語言的檔案，加上一般文字檔。小寫、不含點、已排序。
/// The extensions the editor can offer to open for the system: these languages' files plus plain text. Lower case, without the
/// dot, sorted.
QStringList openableExtensions(const QList<LanguageDefinition>& languages);

/// 由所有啟用的外掛建成的語言表：依副檔名或檔名找語言，供上色、註解與語言伺服器使用。
/// The language table built from every enabled plugin: finds a language by extension or file name
/// for highlighting, comments and language servers.
class LanguageRegistry {
public:
    /// 用全域外掛登錄表建成的語言表 / The table built from the global plugin registry.
    static LanguageRegistry& instance();

    void rebuild(const QList<PluginInfo>& plugins);

    const LanguageDefinition* byId(const QString& id) const;
    QString idForPath(const QString& path) const;
    const QList<LanguageDefinition>& languages() const { return languages_; }

private:
    QList<LanguageDefinition> languages_;
    QHash<QString, qsizetype> byId_;
    QHash<QString, qsizetype> byExtension_;
    QHash<QString, qsizetype> byFilename_;
};

}  // namespace je
