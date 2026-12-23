#pragma once

#include <QByteArray>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

struct TSLanguage;
struct TSQuery;
struct TSTree;

namespace je {

/// 語法上色的類別，順序就是 Theme 裡格式表的索引。
/// Highlight categories; the order is the index into the theme's format table.
enum class TokenStyle : std::uint8_t {
    None,
    Keyword,
    String,
    Escape,
    Comment,
    Number,
    Function,
    FunctionBuiltin,
    Decorator,
    Constant,
    ConstantBuiltin,
    Type,
    Property,
    Operator,
    VariableBuiltin,
    Variable,
    Punctuation,
    Parameter,
    Count,
};

/// 把查詢的捕捉名稱對應到類別（取最長的已知前綴）。
/// Map a query capture name to a category, by its longest known prefix.
TokenStyle styleForCapture(QStringView captureName);

/// 一段要上色的文字，位置以 UTF-16 計 / A stretch of text to colour, in UTF-16 positions.
struct HighlightSpan {
    int start = 0;
    int end = 0;
    TokenStyle style = TokenStyle::None;
};

/// 編譯好的 Tree-sitter 高亮查詢，含 #match? 等述詞的求值（C 函式庫本身不做）。
/// A compiled Tree-sitter highlight query, with #match? and friends evaluated (the C library does not).
class HighlightQuery {
public:
    /// 編譯查詢；失敗時回傳空指標並寫入 error / Compile a query; null, with error set, on failure.
    static std::unique_ptr<HighlightQuery> create(const TSLanguage* language, const QByteArray& source, QString* error);
    ~HighlightQuery();

    HighlightQuery(const HighlightQuery&) = delete;
    HighlightQuery& operator=(const HighlightQuery&) = delete;

    /// [start, end) 範圍內的上色片段，依出現順序；後面的片段覆蓋前面的。
    /// The spans inside [start, end), in order; a later span overrides an earlier one.
    std::vector<HighlightSpan> spans(const TSTree* tree, const QString& text, int start, int end,
                                     const std::function<bool()>& stopped = {}) const;

private:
    struct Predicate {
        enum class Kind { Match, NotMatch, Eq, NotEq, AnyOf };
        Kind kind = Kind::Match;
        std::uint32_t capture = 0;
        QRegularExpression regex;
        QString literal;
        QStringList values;
    };

    explicit HighlightQuery(TSQuery* query);
    void loadPredicates();
    bool predicatesHold(std::uint32_t pattern, const void* match, const QString& text) const;

    TSQuery* query_;
    std::vector<TokenStyle> captureStyles_;
    std::vector<std::vector<Predicate>> predicates_;
};

}  // namespace je
