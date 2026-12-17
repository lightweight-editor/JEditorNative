#pragma once

#include "syntax/PythonScopes.h"

#include <QList>

namespace je {

class CodeEditor;

/// 包住某一行的區塊標頭，由外到內：有語法樹的語言用語法樹，其他看縮排。
/// The block headers enclosing a line, outermost first: from the syntax tree when the language has
/// one, from indentation otherwise.
QList<ScopeHeader> editorScopeChain(const CodeEditor* editor, int line);

/// 導覽列上的文字：函式加上 ()，其他語言是那一行去掉空白的開頭 / The breadcrumb label of a header.
QString scopeLabel(const ScopeHeader& header);

}  // namespace je
