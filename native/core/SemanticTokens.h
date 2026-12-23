#pragma once

#include "core/LspTypes.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QList>

#include <span>

namespace je {

/// 語言伺服器對一個名稱的分類；語法上色已經知道的（關鍵字、字串、數字、運算子）不在內。
/// What a language server says a name is; what highlighting already knows (keywords, strings, numbers, operators) is left out.
enum class SemanticKind : quint8 { None, Type, Function, Property, Parameter, Variable, Constant, ConstantBuiltin, Self, Decorator };

/// 一個名稱：行從 0 起算，位置以 UTF-16 計 / One name: 0-based line, UTF-16 positions.
struct SemanticToken {
    int line = 0;
    int start = 0;
    int length = 0;
    SemanticKind kind = SemanticKind::None;
    friend bool operator==(const SemanticToken&, const SemanticToken&) = default;
};

/// 伺服器在 capabilities 宣告的分類名稱 / The token types and modifiers a server declares in its capabilities.
struct SemanticLegend {
    QStringList types;
    QStringList modifiers;
    bool full = false;
    bool range = false;
    bool isValid() const { return !types.isEmpty() && (full || range); }
};
SemanticLegend parseSemanticLegend(const QJsonObject& capabilities);

/// 還原以差值編碼的標記，依位置排序；格式不對時停在那裡，不需要的分類略過。
/// Decode the delta-encoded tokens in document order, stopping at anything malformed and skipping kinds not needed.
QList<SemanticToken> decodeSemanticTokens(const QJsonValue& result, const SemanticLegend& legend);

/// 一份文件目前的標記；編輯後先跟著移動，等伺服器送來新的 / A document's tokens, moved along with edits until the server
/// sends new ones.
class SemanticTokenMap {
public:
    bool isEmpty() const { return tokens_.isEmpty(); }
    /// 某一行的標記 / The tokens of one line.
    std::span<const SemanticToken> line(int line) const;
    /// 換掉 [first, last] 各行的標記，回傳內容有變的行 / Replace the tokens of lines [first, last]; returns the lines that changed.
    QList<int> replace(int first, int last, const QList<SemanticToken>& tokens);
    /// 文字從 start–oldEnd 換成 start–newEnd：後面的標記跟著移動，在名稱裡打字時名稱跟著變長，被換掉的標記消失。
    /// Text changed from start–oldEnd to start–newEnd: later tokens move, a name grows while it is typed in, and tokens whose
    /// text was replaced go away.
    void applyEdit(const LspPosition& start, const LspPosition& oldEnd, const LspPosition& newEnd);
    void clear() { tokens_.clear(); }

private:
    QList<SemanticToken> tokens_;
};

}  // namespace je
