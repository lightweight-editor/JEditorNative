// NavigationActions 的編輯器動作：錯誤跳轉、方法跳轉、括號與區塊、自動縮排、區塊註解、Cyclic Expand Word、
// 敘述與元素搬移、尋找游標處的字、摺疊進階、編號與記號書籤、每行行尾加游標。
// The editor actions of NavigationActions: error and method stepping, brackets and blocks,
// auto-indent, block comments, Cyclic Expand Word, statement and element moves, finding the word at
// the caret, folding extras, numbered and mnemonic bookmarks, and carets at line ends.

#include "ui/NavigationActions.h"

#include "core/BreakpointStore.h"
#include "core/EditorNavigation.h"
#include "core/LanguageRegistry.h"
#include "core/Settings.h"
#include "syntax/SyntaxNavigation.h"
#include "syntax/SyntaxOutline.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/FoldingController.h"
#include "ui/MultiCursor.h"
#include "ui/QuickOpenDialog.h"

#include <QFileInfo>
#include <QInputDialog>
#include <QPointer>
#include <QMainWindow>
#include <QStatusBar>
#include <QTextBlock>
#include <QToolTip>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr char kMnemonicsKey[] = "mnemonicBookmarks";

QStringList documentLines(const CodeEditor* editor) {
    return editor->currentText().split(u'\n');
}

// 一段行（含頭尾）的文字與它在文件裡的起訖位置 / The text of a run of lines and where it sits.
struct LineBlock {
    int start;
    int end;
    QString text;
};

LineBlock linesOf(const CodeEditor* editor, int first, int last) {
    const QTextBlock top = editor->document()->findBlockByNumber(first);
    const QTextBlock bottom = editor->document()->findBlockByNumber(last);
    const int start = top.position();
    const int end = bottom.position() + bottom.length() - 1;
    return {start, end, editor->currentText().mid(start, end - start)};
}

void showAtCaret(CodeEditor* editor, const QString& text) {
    QToolTip::showText(editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()), text, editor);
}

}  // namespace

void NavigationActions::stepDiagnostic(bool forward) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    const std::optional<Diagnostic> next =
        nextDiagnostic(editor->diagnostics(), editor->lspPosition(editor->textCursor().position()), forward);
    if (!next) {
        window_->statusBar()->showMessage(tr("No problems in this file"), kStatusMessageMs);
        return;
    }
    editor->goTo(next->range.start);
    window_->statusBar()->showMessage(next->message.section(u'\n', 0, 0), kStatusMessageMs);
}

void NavigationActions::showErrorDescription() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    const LspPosition caret = editor->lspPosition(editor->textCursor().position());
    QStringList messages;
    for (const Diagnostic& diagnostic : editor->diagnostics()) {
        if (diagnostic.range.start.line <= caret.line && diagnostic.range.end.line >= caret.line) {
            messages.append(diagnostic.source.isEmpty() ? diagnostic.message
                                                        : QStringLiteral("[%1] %2").arg(diagnostic.source, diagnostic.message));
        }
    }
    if (messages.isEmpty()) {
        window_->statusBar()->showMessage(tr("No problem on this line"), kStatusMessageMs);
        return;
    }
    showAtCaret(editor, messages.join(QStringLiteral("\n\n")));
}

void NavigationActions::stepMethod(int direction) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    const int line = editor->textCursor().blockNumber();
    const QPointer<CodeEditor> target = editor;
    const auto jump = [target, line, direction](const QList<SymbolEntry>& symbols) {
        QList<int> lines;
        for (const SymbolEntry& symbol : symbols) {
            lines.append(symbol.position.line);
        }
        if (target == nullptr) {
            return;
        }
        if (const std::optional<int> next = adjacentLine(lines, line, direction)) {
            target->goTo({*next, 0});
        }
    };
    if (editor->syntaxTree() != nullptr) {
        jump(syntaxSymbols(editor->syntaxTree()->completeTree(), editor->currentText()));
    } else if (EditorLsp* lsp = currentLsp(); lsp != nullptr && lsp->canListSymbols()) {
        lsp->requestSymbols(jump);
    }
}

void NavigationActions::matchBrace() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    int target = matchingBracketPosition(editor->currentText(), editor->textCursor().position());
    if (target < 0) {
        // 不在括號旁：跳到包住游標的那對括號的開頭 / Not next to a bracket: go to the enclosing pair's opener.
        if (const auto pair = enclosingBracketPair(editor->currentText(), editor->textCursor().position())) {
            target = pair->first;
        }
    }
    if (target >= 0) {
        QTextCursor cursor = editor->textCursor();
        cursor.setPosition(target);
        editor->setTextCursor(cursor);
    }
}

void NavigationActions::codeBlockEdge(bool end, bool select) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    QTextCursor cursor = editor->textCursor();
    int target = -1;
    if (const auto pair = enclosingBracketPair(editor->currentText(), cursor.position())) {
        target = end ? pair->second : pair->first + 1;
    } else {
        const auto [first, last] = indentedBlockLines(documentLines(editor), cursor.blockNumber());
        const QTextBlock block = editor->document()->findBlockByNumber(end ? last : first);
        target = end ? block.position() + block.length() - 1
                     : block.position() + static_cast<int>(block.text().size() - block.text().trimmed().size());
    }
    cursor.setPosition(target, select ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor);
    editor->setTextCursor(cursor);
}

void NavigationActions::autoIndentLines() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    QTextCursor cursor = editor->textCursor();
    QTextCursor start(editor->document());
    start.setPosition(cursor.selectionStart());
    QTextCursor stop(editor->document());
    stop.setPosition(cursor.selectionEnd());
    const int first = start.blockNumber();
    const int last = stop.blockNumber();
    const QStringList indented = je::autoIndentLines(documentLines(editor), first, last, CodeEditor::kIndentWidth,
                                                 editor->languageId() == QStringLiteral("python"));
    const LineBlock block = linesOf(editor, first, last);
    const QString replacement = indented.join(u'\n');
    if (replacement == block.text) {
        return;
    }
    QTextCursor edit(editor->document());
    edit.beginEditBlock();
    edit.setPosition(block.start);
    edit.setPosition(block.end, QTextCursor::KeepAnchor);
    edit.insertText(replacement);
    edit.endEditBlock();
}

void NavigationActions::blockComment() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    const LanguageDefinition* language = LanguageRegistry::instance().byId(editor->languageId());
    if (language == nullptr || language->blockCommentStart.isEmpty()) {
        // Python 之類沒有區塊註解：改用行註解，和 PyCharm 一樣 / No block comments (Python): fall back to line comments.
        editor->toggleComment();
        return;
    }
    const QString open = language->blockCommentStart;
    const QString close = language->blockCommentEnd;
    QTextCursor cursor = editor->textCursor();
    if (!cursor.hasSelection()) {
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    }
    const QString selected = cursor.selectedText();
    const bool commented = selected.startsWith(open) && selected.endsWith(close) && selected.size() >= open.size() + close.size();
    cursor.insertText(commented ? selected.mid(open.size(), selected.size() - open.size() - close.size())
                                : open + selected + close);
}

void NavigationActions::cyclicExpandWord(bool backward) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    const int caret = editor->textCursor().position();
    // 連按時從上一次換上的字繼續輪替 / Pressed again: keep cycling from the word put in last time.
    const bool continuing = expansionEditor_ == editor && caret == expansionEnd_ && !expansionCandidates_.isEmpty();
    if (!continuing) {
        expansionCandidates_ = wordExpansions(editor->currentText(), caret);
        expansionStart_ = editor->identifierStart(caret);
        expansionIndex_ = -1;
        expansionEditor_ = editor;
        if (expansionCandidates_.isEmpty()) {
            window_->statusBar()->showMessage(tr("No word to expand to"), kStatusMessageMs);
            return;
        }
    }
    const int count = static_cast<int>(expansionCandidates_.size());
    expansionIndex_ = backward ? (expansionIndex_ <= 0 ? count - 1 : expansionIndex_ - 1) : (expansionIndex_ + 1) % count;
    QTextCursor cursor = editor->textCursor();
    cursor.setPosition(expansionStart_);
    cursor.setPosition(caret, QTextCursor::KeepAnchor);
    cursor.insertText(expansionCandidates_[expansionIndex_]);
    editor->setTextCursor(cursor);
    expansionEnd_ = cursor.position();
}

void NavigationActions::moveStatement(int direction) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    const int line = editor->textCursor().blockNumber();
    const auto swap = editor->syntaxTree() != nullptr ? statementSwap(editor->syntaxTree()->completeTree(), line, direction) : std::nullopt;
    if (!swap) {
        // 沒有語法樹時和 Move Line 一樣 / Without a syntax tree it behaves like Move Line.
        editor->moveLines(direction);
        return;
    }
    const auto& [current, neighbour] = *swap;
    const LineSpan upper = direction < 0 ? neighbour : current;
    const LineSpan lower = direction < 0 ? current : neighbour;
    const LineBlock top = linesOf(editor, upper.first, upper.last);
    const LineBlock bottom = linesOf(editor, lower.first, lower.last);
    const QString between = editor->currentText().mid(top.end, bottom.start - top.end);
    const int column = editor->textCursor().positionInBlock();
    const int offsetInCurrent = line - current.first;
    QTextCursor edit(editor->document());
    edit.beginEditBlock();
    edit.setPosition(top.start);
    edit.setPosition(bottom.end, QTextCursor::KeepAnchor);
    edit.insertText(bottom.text + between + top.text);
    edit.endEditBlock();
    // 游標跟著搬動的敘述走 / The caret moves with the statement.
    const int newFirst = direction < 0 ? upper.first : upper.first + (lower.last - lower.first) + 1 + (lower.first - upper.last - 1);
    editor->goTo({newFirst + offsetInCurrent, column});
}

void NavigationActions::moveElement(int direction) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr || editor->syntaxTree() == nullptr) {
        return;
    }
    const auto swap = elementSwap(editor->syntaxTree()->completeTree(), editor->textCursor().position(), direction);
    if (!swap) {
        return;
    }
    const QString& text = editor->currentText();
    const QString first = text.mid(swap->firstStart, swap->firstEnd - swap->firstStart);
    const QString second = text.mid(swap->secondStart, swap->secondEnd - swap->secondStart);
    const int caretOffset = editor->textCursor().position() - (direction < 0 ? swap->secondStart : swap->firstStart);
    QTextCursor edit(editor->document());
    edit.beginEditBlock();
    // 後面的先換，前面的位置才不會動 / Replace the later range first so the earlier positions stay valid.
    edit.setPosition(swap->secondStart);
    edit.setPosition(swap->secondEnd, QTextCursor::KeepAnchor);
    edit.insertText(first);
    edit.setPosition(swap->firstStart);
    edit.setPosition(swap->firstEnd, QTextCursor::KeepAnchor);
    edit.insertText(second);
    edit.endEditBlock();
    QTextCursor cursor = editor->textCursor();
    const int newStart = direction < 0 ? swap->firstStart
                                       : swap->secondStart + static_cast<int>(second.size()) - static_cast<int>(first.size());
    cursor.setPosition(newStart + caretOffset);
    editor->setTextCursor(cursor);
}

void NavigationActions::findWordAtCaret(bool backward) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    const QString word = editor->textCursor().hasSelection() ? editor->textCursor().selectedText() : editor->wordAt(editor->textCursor());
    if (word.isEmpty()) {
        return;
    }
    QTextDocument::FindFlags flags = QTextDocument::FindCaseSensitively | QTextDocument::FindWholeWords;
    if (backward) {
        flags |= QTextDocument::FindBackward;
    }
    QTextCursor from = editor->textCursor();
    if (!backward && !from.hasSelection()) {
        from.setPosition(editor->identifierStart(from.position()) + static_cast<int>(word.size()));
    }
    QTextCursor found = editor->document()->find(word, backward ? from.selectionStart() : from.selectionEnd(), flags);
    if (found.isNull()) {
        // 到底了就從另一頭繞回來 / At the end, wrap around from the other side.
        QTextCursor wrap(editor->document());
        wrap.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
        found = editor->document()->find(word, wrap, flags);
    }
    if (!found.isNull()) {
        editor->setTextCursor(found);
    }
}

void NavigationActions::foldSelection() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr || !editor->textCursor().hasSelection()) {
        return;
    }
    QTextCursor start(editor->document());
    start.setPosition(editor->textCursor().selectionStart());
    QTextCursor stop(editor->document());
    stop.setPosition(editor->textCursor().selectionEnd());
    editor->folding()->foldCustom({start.blockNumber(), stop.blockNumber()});
}

void NavigationActions::foldRecursively(bool fold) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    FoldingController* folding = editor->folding();
    const int line = editor->textCursor().blockNumber();
    // 包住游標的最外層區段，以及它裡面所有的區段 / The outermost region around the caret and all inside it.
    const FoldRange* outer = nullptr;
    for (const FoldRange& range : folding->ranges()) {
        if (range.startLine <= line && range.endLine >= line && (outer == nullptr || range.startLine < outer->startLine)) {
            outer = &range;
        }
    }
    if (outer == nullptr) {
        return;
    }
    const FoldRange target = *outer;
    QList<int> starts;
    for (const FoldRange& range : folding->ranges()) {
        if (range.startLine >= target.startLine && range.endLine <= target.endLine) {
            starts.append(range.startLine);
        }
    }
    // 收起時由內往外，展開時由外往內 / Fold from the inside out, unfold from the outside in.
    std::sort(starts.begin(), starts.end(), [fold](int left, int right) { return fold ? left > right : left < right; });
    for (const int start : starts) {
        fold ? folding->fold(start) : folding->unfold(start);
    }
}

void NavigationActions::foldToLevel(int level, bool all) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    FoldingController* folding = editor->folding();
    const QList<FoldRange> ranges = folding->ranges();
    const int line = editor->textCursor().blockNumber();
    const auto depthOf = [&ranges](const FoldRange& inner) {
        int depth = 0;
        for (const FoldRange& range : ranges) {
            if (range != inner && range.startLine <= inner.startLine && range.endLine >= inner.endLine) {
                ++depth;
            }
        }
        return depth;
    };
    // 只處理游標所在的區段（Expand to Level）或整個檔案（Expand All to Level）
    // Only the region at the caret (Expand to Level), or the whole file (Expand All to Level).
    std::optional<FoldRange> scope;
    if (!all) {
        for (const FoldRange& range : ranges) {
            if (range.startLine <= line && range.endLine >= line && (!scope || range.startLine > scope->startLine)) {
                scope = range;
            }
        }
        if (!scope) {
            return;
        }
    }
    const int base = scope ? depthOf(*scope) : 0;
    for (const FoldRange& range : ranges) {
        if (scope && (range.startLine < scope->startLine || range.endLine > scope->endLine)) {
            continue;
        }
        depthOf(range) - base < level ? folding->unfold(range.startLine) : folding->fold(range.startLine);
    }
}

void NavigationActions::toggleNumberedBookmark(int number) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr || editor->filePath().isEmpty()) {
        return;
    }
    const QChar mnemonic = QChar(u'0' + number);
    const NavigationPoint here = placeOf(editor);
    BreakpointStore* bookmarks = hooks_.bookmarks();
    const auto existing = mnemonics_.constFind(mnemonic);
    const bool sameLine = existing != mnemonics_.cend() && existing->line == here.line && pathKey(existing->path) == pathKey(here.path);
    if (sameLine) {
        mnemonics_.remove(mnemonic);
        if (bookmarks != nullptr && bookmarks->contains(here.path, here.line)) {
            bookmarks->toggle(here.path, here.line);
        }
    } else {
        mnemonics_.insert(mnemonic, here);
        if (bookmarks != nullptr && !bookmarks->contains(here.path, here.line)) {
            bookmarks->toggle(here.path, here.line);
        }
    }
    saveMnemonics();
    editor->gutter()->update();
}

void NavigationActions::saveMnemonics() {
    QStringList saved;
    for (auto it = mnemonics_.cbegin(); it != mnemonics_.cend(); ++it) {
        saved.append(QStringLiteral("%1\t%2\t%3").arg(it.key()).arg(it->line).arg(it->path));
    }
    openSettings()->setValue(projectKey(hooks_.projectRoot(), QLatin1StringView(kMnemonicsKey)), saved);
    refreshBookmarks();
}

void NavigationActions::goToNumberedBookmark(int number) {
    const auto it = mnemonics_.constFind(QChar(u'0' + number));
    if (it == mnemonics_.cend()) {
        window_->statusBar()->showMessage(tr("Bookmark %1 is not set (Ctrl+Shift+%1 sets it)").arg(number), kStatusMessageMs);
        return;
    }
    hooks_.recordPlace();
    hooks_.openLocation(it->path, {it->line, 0});
}

void NavigationActions::toggleMnemonicBookmark() {
    bool accepted = false;
    const QString choice = QInputDialog::getText(window_, tr("Bookmark Mnemonic"), tr("A digit or letter (0-9, A-Z):"),
                                                 QLineEdit::Normal, QString(), &accepted).trimmed().toUpper();
    if (!accepted || choice.size() != 1 || !choice[0].isLetterOrNumber()) {
        return;
    }
    if (choice[0].isDigit()) {
        toggleNumberedBookmark(choice[0].digitValue());
        return;
    }
    // 字母記號沿用同一套儲存：以字元為鍵 / Letter mnemonics share the same storage, keyed by the character.
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    mnemonics_.insert(choice[0], placeOf(editor));
    if (BreakpointStore* bookmarks = hooks_.bookmarks(); bookmarks != nullptr && !bookmarks->contains(editor->filePath(), placeOf(editor).line)) {
        bookmarks->toggle(editor->filePath(), placeOf(editor).line);
    }
    saveMnemonics();
    editor->gutter()->update();
}

void NavigationActions::goToMnemonic() {
    auto* dialog = new QuickOpenDialog(window_, tr("Go to mnemonic"));
    QList<QuickItem> items;
    for (auto it = mnemonics_.cbegin(); it != mnemonics_.cend(); ++it) {
        items.append({QString(it.key()), QStringLiteral("%1:%2").arg(QFileInfo(it->path).fileName()).arg(it->line + 1),
                      QVariantList{it->path, it->line}});
    }
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) {
        const QVariantList point = value.toList();
        hooks_.recordPlace();
        hooks_.openLocation(point.value(0).toString(), {point.value(1).toInt(), 0});
    });
    dialog->popup();
}

void NavigationActions::addCaretsToLineEnds() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr || !editor->textCursor().hasSelection()) {
        return;
    }
    QTextCursor start(editor->document());
    start.setPosition(editor->textCursor().selectionStart());
    QTextCursor stop(editor->document());
    stop.setPosition(editor->textCursor().selectionEnd());
    QList<QTextCursor> cursors;
    for (QTextBlock block = start.block(); block.isValid() && block.blockNumber() <= stop.blockNumber(); block = block.next()) {
        QTextCursor cursor(block);
        cursor.movePosition(QTextCursor::EndOfBlock);
        cursors.append(cursor);
    }
    editor->setTextCursor(cursors.takeLast());
    editor->multiCursor()->setExtraCursors(cursors);
}

}  // namespace je
