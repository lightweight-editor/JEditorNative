#include "ui/EditorScopes.h"

#include "core/EditorGuides.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"

#include <QTextBlock>

#include <algorithm>

namespace je {

namespace {

// 沒有語法樹時往上看多少行：夠深的巢狀都找得到，又不會每次掃整個檔
// How far up to look without a syntax tree: deep enough for real nesting, without scanning the whole file.
constexpr int kIndentLookback = 2000;
constexpr int kLabelLength = 60;

}  // namespace

QList<ScopeHeader> editorScopeChain(const CodeEditor* editor, int line) {
    if (editor->syntaxTree() != nullptr && editor->syntaxTree()->tree() != nullptr && editor->languageId() == "python") {
        return pythonScopeChain(editor->syntaxTree()->tree(), editor->currentText(), line);
    }
    const int first = std::max(0, line - kIndentLookback);
    QStringList lines;
    for (QTextBlock block = editor->document()->findBlockByNumber(first); block.isValid() && block.blockNumber() <= line;
         block = block.next()) {
        lines.append(block.text());
    }
    QList<ScopeHeader> chain;
    for (const int index : indentScopeLines(lines, line - first, CodeEditor::kIndentWidth)) {
        chain.append({first + index, line, lines[index].trimmed().left(kLabelLength), false});
    }
    return chain;
}

QString scopeLabel(const ScopeHeader& header) {
    // 語法樹給的是識別字（函式加上 ()）；縮排找到的是整行文字，原樣顯示
    // The syntax tree gives identifiers (functions get "()"); indentation gives whole lines, shown as they are.
    const bool identifier = !header.name.isEmpty()
                            && std::all_of(header.name.cbegin(), header.name.cend(),
                                           [](QChar ch) { return ch.isLetterOrNumber() || ch == u'_'; });
    return identifier && !header.isClass ? header.name + QStringLiteral("()") : header.name;
}

}  // namespace je
