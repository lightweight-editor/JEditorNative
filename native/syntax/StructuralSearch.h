#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>
#include <optional>

namespace je {

/// 範本裡一個 $name$ 變數的條件（PyCharm 的 Edit Variables）。
/// The constraints of one $name$ variable in a template (PyCharm's Edit Variables).
struct StructuralVariable {
    static constexpr int kUnlimited = -1;
    QString name;
    /// 每個符合節點的文字都要完整符合（或在 invert 時完全不符合）/ Every matched node's whole text must match it.
    QString regex;
    bool invert = false;
    /// 只在變數佔據清單的一格（引數、參數、區塊裡的敘述）時有作用 / Used only when the variable fills a list slot.
    int minCount = 1;
    int maxCount = 1;
    friend bool operator==(const StructuralVariable&, const StructuralVariable&) = default;
};

/// 一組搜尋範本、取代範本與變數條件；name 只用於儲存的範本。
/// A search template, a replacement template and the variable constraints; name is for saved templates.
struct StructuralTemplate {
    QString name;
    QString search;
    QString replacement;
    QList<StructuralVariable> variables;
    /// 空白表示整個符合處；否則回報這個變數的範圍 / Empty reports the complete match, else this variable's range.
    QString target;
    friend bool operator==(const StructuralTemplate&, const StructuralTemplate&) = default;
};

/// 位置是 UTF-16 字元位移；空的清單變數 start 與 end 為 -1。
/// Offsets are UTF-16 positions; an empty list variable has start and end of -1.
struct StructuralBinding {
    QString name;
    int start = -1;
    int end = -1;
};

struct StructuralMatch {
    int start = 0;
    int end = 0;
    QList<StructuralBinding> bindings;
};

struct StructuralScope {
    static constexpr int kDefaultMaxMatches = 10000;
    int start = 0;
    /// -1 表示到文字結尾 / -1 means the end of the text.
    int end = -1;
    /// 取代時關掉，避免重疊的修改 / Off for replacing, so edits never overlap.
    bool nested = true;
    int maxMatches = kDefaultMaxMatches;
    const std::atomic_bool* cancel = nullptr;
};

/// PyCharm 的結構化搜尋與取代（Python）。範本是帶 $name$ 變數的 Python 程式碼，以 Tree-sitter 解析後逐節點比對：
/// 空白、註解、多餘括號與結尾逗號不影響比對。編譯後的物件不可變，可以複製到工作執行緒使用。
/// PyCharm's Structural Search and Replace for Python. A template is Python code with $name$ variables,
/// parsed by Tree-sitter and compared node by node: whitespace, comments, redundant parentheses and
/// trailing commas never matter. A compiled search is immutable and can be copied to a worker thread.
class StructuralSearch {
public:
    /// 範本無效時回傳空值並寫入 error / Nothing, with error set, when the template is invalid.
    static std::optional<StructuralSearch> compile(const StructuralTemplate& spec, QString* error);

    QList<StructuralMatch> findMatches(const QString& source, const StructuralScope& scope = {}) const;
    /// 套用取代範本，多行內容依符合處所在行重新縮排 / Apply the replacement, re-indenting to the match's line.
    QString replacementFor(const QString& source, const StructuralMatch& match) const;

    struct Pattern;

private:
    explicit StructuralSearch(std::shared_ptr<const Pattern> pattern) : pattern_(std::move(pattern)) {}
    std::shared_ptr<const Pattern> pattern_;
};

/// 範本裡依出現順序列出的變數名稱 / The variable names of a template, in order of appearance.
QStringList structuralVariableNames(const QString& templateText);
/// 每個變數的預設條件：區塊與參數清單裡、或名稱是複數（args、items）的清單變數預設 0 到無限次，其餘剛好一次。
/// Default constraints: list variables in blocks and parameter lists, or with a plural name (args, items),
/// default to 0..unlimited; all others to exactly one.
QList<StructuralVariable> defaultStructuralVariables(const QString& search);
/// 類似 PyCharm 內建的範例範本 / Built-in examples like PyCharm's.
QList<StructuralTemplate> builtinStructuralTemplates();

QByteArray saveStructuralTemplates(const QList<StructuralTemplate>& templates);
QList<StructuralTemplate> loadStructuralTemplates(const QByteArray& json);

}  // namespace je
