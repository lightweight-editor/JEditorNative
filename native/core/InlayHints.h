#pragma once

#include "core/LspTypes.h"

#include <QJsonValue>
#include <QList>
#include <QString>

namespace je {

/// LSP 的一個嵌入提示 / One LSP inlay hint.
struct InlayHint {
    enum class Kind { Other = 0, Type = 1, Parameter = 2 };
    LspPosition position;
    QString label;
    Kind kind = Kind::Other;
    bool paddingLeft = false;
    bool paddingRight = false;
};

/// 解析 textDocument/inlayHint 的結果；標籤可以是字串或 InlayHintLabelPart 陣列。
/// Parse a textDocument/inlayHint result; a label is a string or an array of InlayHintLabelParts.
QList<InlayHint> parseInlayHints(const QJsonValue& result);

/// 一行要顯示的提示文字：提示畫在行尾（只畫、不插入文字，游標位置不受影響），依位置排序後接起來。
/// showTypes / showParameters 選擇要哪幾種。
/// The hint text shown for one line: hints are drawn at the end of the line (painted only, never
/// inserted, so caret positions are untouched), joined in position order. showTypes and
/// showParameters choose which kinds appear.
QString inlayLineText(QList<InlayHint> hints, bool showTypes, bool showParameters);

}  // namespace je
