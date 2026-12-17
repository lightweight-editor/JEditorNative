#pragma once

#include "syntax/TreeSitterHighlighter.h"

#include <QJsonObject>
#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QSyntaxHighlighter>

#include <functional>
#include <memory>
#include <vector>

namespace je {

class DocumentMirror;
class SyntaxTree;
struct LanguageDefinition;

/// 編譯好的正規表示式上色規則，同一種語言的所有分頁共用一份。
/// Compiled regex highlighting rules, one copy shared by every tab of a language.
///
/// The format (a language's "highlight" object in plugin.json):
/// - "keywords": { "<style>": ["word", ...] }, matched as whole words;
/// - "rules": [ { "match": "<regex>", "style": "<style>", "captures": { "1": "<style>" } } ];
/// - "regions": [ { "begin": "<regex>", "end": "<regex>", "style": "<style>" } ] spanning lines;
/// - "ignoreCase": true makes keywords case-insensitive.
/// Styles are Tree-sitter capture names such as "keyword", "string" or "function.builtin".
class HighlightRules {
public:
    /// 一段上色：位置與長度以 UTF-16 計 / One coloured stretch, position and length in UTF-16 units.
    using Sink = std::function<void(int start, int length, TokenStyle style)>;

    /// 編譯規則；有規則寫錯時跳過那一條並把原因加進 errors。
    /// Compile rules; a broken rule is skipped and the reason added to errors.
    static std::shared_ptr<const HighlightRules> compile(const QJsonObject& highlight, QStringList* errors);

    /// 某語言共用的規則（第一次用到時編譯），沒有規則時回傳空指標。
    /// The shared rules of a language, compiled on first use; null when it has none.
    static std::shared_ptr<const HighlightRules> forLanguage(const QString& languageId);
    /// 外掛重新載入後清掉快取 / Drop the cache after plugins were reloaded.
    static void clearCache();

    /// 上色一行：previousState 是上一行結束時所在的跨行區域（-1 表示沒有），回傳這一行結束時的狀態。
    /// Colour one line: previousState is the multi-line region the previous line ended in (-1 for
    /// none); returns the state at the end of this line.
    int highlightLine(const QString& text, int previousState, const Sink& sink,
                      const std::function<bool()>& stopped = {}) const;

    bool isEmpty() const { return regions_.empty() && rules_.empty(); }

private:
    struct Rule {
        QRegularExpression pattern;
        TokenStyle style = TokenStyle::None;
        QList<std::pair<int, TokenStyle>> captures;
    };
    struct Region {
        QRegularExpression begin;
        QRegularExpression end;
        TokenStyle style = TokenStyle::None;
    };

    void addKeywords(const QJsonObject& keywords, bool ignoreCase);
    void addRules(const QJsonArray& rules, QStringList* errors);
    void addRegions(const QJsonArray& regions, QStringList* errors);
    void emitRule(const Rule& rule, const QRegularExpressionMatch& match, const Sink& sink) const;
    int finishRegion(const QString& text, int regionIndex, int from, int start, const Sink& sink, int* next) const;

    std::vector<Region> regions_;
    // 關鍵字排在一般規則前面：同一位置開始時關鍵字優先（"if (" 不會被當成函式呼叫）
    // Keywords come before ordinary rules: at the same start a keyword wins, so "if (" is not a call.
    std::vector<Rule> rules_;
};

/// 工作執行緒產生文件的顏色索引，主執行緒按小批次套用最新版本。
/// A worker computes styles for a snapshot. The GUI applies the latest revision in small batches.
class RuleHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    RuleHighlighter(QTextDocument* document, DocumentMirror* mirror, const LanguageDefinition& language,
                    const TokenFormats& formats, SyntaxTree* pluginTree = nullptr);
    ~RuleHighlighter() override;

    void setFormats(const TokenFormats& formats);

protected:
    void highlightBlock(const QString& text) override;

private:
    void edited();
    void scan();
    void paintBatch();

    struct State;
    std::unique_ptr<State> state_;
    TokenFormats formats_;
};

}  // namespace je
