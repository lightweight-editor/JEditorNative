#pragma once

#include "syntax/PythonIntentions.h"

#include <QList>
#include <QString>

#include <optional>

struct TSTree;

namespace je {

/// Surround With（Ctrl+Alt+T）的選項：整行選取時是 if/while/for/try/with，行內選取時是 (…)、not (…)、str(…)。
/// The Surround With (Ctrl+Alt+T) choices: if/while/for/try/with for whole lines, and (…), not (…) and str(…)
/// for a selection inside a line.
QList<IntentionOffer> pythonSurroundOptions(const QString& text, int selectionStart, int selectionEnd);

/// Unwrap/Remove（Ctrl+Shift+Delete）的選項：拆掉游標所在的 if/else/for/while/with/try 或括號。
/// The Unwrap/Remove (Ctrl+Shift+Delete) choices: unwrap the if/else/for/while/with/try or parentheses at the caret.
QList<IntentionOffer> pythonUnwrapOptions(const TSTree* tree, const QString& text, int position);

/// Complete Current Statement（Ctrl+Shift+Enter）：補上冒號或括號並換到下一行。
/// Complete Current Statement (Ctrl+Shift+Enter): add the missing colon or brackets and move to the next line.
IntentionOffer pythonCompleteStatement(const QString& text, int position);

/// 後綴範本：expr.if 等按 Tab 展開；replaceFrom 是運算式的起點，body 是即時範本格式的內容。
/// Postfix templates: expr.if and friends expand on Tab; replaceFrom is where the expression starts and
/// body is in live-template syntax.
struct PostfixExpansion {
    int replaceFrom = 0;
    QString body;
};
std::optional<PostfixExpansion> pythonPostfixAt(const QString& text, int position);

/// 類別裡打 "def name(" 時要自動補上的第一個參數："self"、"cls"，或空字串。
/// The first parameter to fill in when "def name(" is typed in a class: "self", "cls" or nothing.
QString pythonMethodFirstParameter(const QString& text, int position);

}  // namespace je
