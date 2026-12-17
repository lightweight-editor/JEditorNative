#pragma once

#include <QString>

#include <functional>
#include <optional>

class QWidget;

namespace je {

class CodeEditor;

/// 把 core 的文字轉換套用到編輯器：選取範圍（沒選取時依 Scope 取行、字或整份），一個復原步驟。
/// Apply core text transforms to an editor: to the selection, or by Scope to the line, word or
/// document when nothing is selected, as one undo step.
namespace text_actions {

enum class Scope { SelectionOrLine, SelectionOrWord, SelectionOrDocument };

/// 轉換回傳空值表示輸入不合法（例如不是 Base64），這時顯示訊息、不改文字。
/// A transform returning nothing means the input was invalid (not Base64, say): a message shows and
/// the text stays.
using Transform = std::function<std::optional<QString>(const QString&)>;
void apply(CodeEditor* editor, Scope scope, const Transform& transform);

/// Extend / Shrink Selection（Ctrl+W / Ctrl+Shift+W）。
void extendSelection(CodeEditor* editor);
void shrinkSelection(CodeEditor* editor);

void incrementNumber(CodeEditor* editor, int delta);
void showStatistics(CodeEditor* editor, QWidget* parent);
void alignByDelimiter(CodeEditor* editor, QWidget* parent);
/// 沒有語言伺服器時排版 JSON；失敗時寫入 error / Reformat JSON without a server; error is set on failure.
bool reformatJson(CodeEditor* editor, QString* error);

}  // namespace text_actions

}  // namespace je
