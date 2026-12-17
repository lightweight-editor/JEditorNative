#include "ui/SnippetController.h"

#include "syntax/PythonEditing.h"

#include "core/TextIndent.h"
#include "ui/CodeEditor.h"
#include "ui/Theme.h"

#include <QKeyEvent>
#include <QTextBlock>

namespace je {

SnippetController::SnippetController(CodeEditor* editor) : QObject(editor), editor_(editor) {
    editor_->installEventFilter(this);
    connect(editor_, &CodeEditor::saved, &SnippetLibrary::instance(), &SnippetLibrary::documentSaved);
    // 復原整個範本時，游標會停在恢復的原文內，必須先停止鏡像同步。
    // Undoing the insertion leaves the tracked cursors inside the restored text. Retire mirrors first.
    connect(editor_->document(), &QTextDocument::contentsChange, this, [this](int position, int, int) {
        if (isActive() && (editor_->isReadOnly() || editor_->document()->availableUndoSteps() < insertionStep_)) {
            finish();
        }
        if (!isActive() || syncing_) {
            return;
        }
        const Occurrence& primary = fields_[current_].occurrences.first();
        if (position >= primary.start.position() && position <= primary.end.position()) {
            syncMirrors();
        }
    });
}

bool SnippetController::eventFilter(QObject* watched, QEvent* event) {
    const bool typing = event->type() == QEvent::KeyPress || event->type() == QEvent::InputMethod;
    if (watched != editor_ || !typing || editor_->isReadOnly()) {
        return QObject::eventFilter(watched, event);
    }
    if (event->type() == QEvent::InputMethod) {
        return isActive() && handleWithMirrors(event);
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    const Qt::KeyboardModifiers modifiers = key->modifiers() & ~Qt::KeypadModifier;
    if (isActive() && key->key() == Qt::Key_Escape) {
        finish();
        return false;
    }
    if (isActive() && (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab)) {
        selectField(current_ + (key->key() == Qt::Key_Backtab ? -1 : 1));
        return true;
    }
    if (key->key() == Qt::Key_Tab && modifiers == Qt::NoModifier && !editor_->textCursor().hasSelection()) {
        return tryExpand();
    }
    return isActive() && typeIntoField(key);
}

bool SnippetController::typeIntoField(const QKeyEvent* key) {
    QTextCursor cursor = editor_->textCursor();
    const Occurrence& primary = fields_[current_].occurrences.first();
    const int start = primary.start.position();
    const int end = primary.end.position();
    if (cursor.selectionStart() < start || cursor.selectionEnd() > end) {
        return false;
    }
    const bool backspace = key->key() == Qt::Key_Backspace;
    const bool remove = key->key() == Qt::Key_Delete;
    const bool printable = !key->text().isEmpty() && key->text()[0].isPrint()
                           && (key->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) == 0;
    if (!backspace && !remove && !printable) {
        return false;
    }
    // 自己改文字並同步鏡像，全在同一個編輯區塊：Ctrl+Z 一次就一起復原
    // Edit the text and the mirrors here, in one edit block, so a single undo reverts both.
    cursor.beginEditBlock();
    if (cursor.hasSelection()) {
        cursor.removeSelectedText();
    } else if (backspace && cursor.position() > start) {
        cursor.deletePreviousChar();
    } else if (remove && cursor.position() < end) {
        cursor.deleteChar();
    }
    if (printable) {
        cursor.insertText(key->text());
    }
    syncMirrors();
    cursor.endEditBlock();
    editor_->setTextCursor(cursor);
    return true;
}

bool SnippetController::handleWithMirrors(QEvent* event) {
    if (handlingKey_) {
        return false;
    }
    // 打的字與同步到鏡像欄位的修改包成同一個編輯區塊，Ctrl+Z 一次就一起復原
    // The typed text and the mirror updates share one edit block, so a single undo reverts both.
    handlingKey_ = true;
    QTextCursor block(editor_->document());
    block.beginEditBlock();
    static_cast<QObject*>(editor_)->event(event);
    // 編輯區塊結束前 contentsChange 還不會發出，所以在這裡直接同步 / contentsChange waits for the block's end, so sync here.
    syncMirrors();
    block.endEditBlock();
    handlingKey_ = false;
    return true;
}

bool SnippetController::tryExpand() {
    const QTextCursor cursor = editor_->textCursor();
    const int start = editor_->identifierStart(cursor.position());
    if (cursor.position() - start > kMaxSnippetTrigger) {
        return false;
    }
    const QString trigger = editor_->currentText().mid(start, cursor.position() - start);
    if (trigger.isEmpty()) {
        return false;
    }
    if (const auto snippet = SnippetLibrary::instance().find(editor_->languageId(), trigger)) {
        return expand(*snippet, start);
    }
    // PyCharm 的後綴範本：expr.if、expr.for…，在即時範本之後才試
    // PyCharm's postfix templates (expr.if, expr.for…), tried after the live templates.
    if (editor_->languageId() == "python") {
        if (const std::optional<PostfixExpansion> postfix = pythonPostfixAt(editor_->currentText(), cursor.position())) {
            return expand(Snippet{QString(), QString(), postfix->body, QStringLiteral("python")}, postfix->replaceFrom);
        }
    }
    return false;
}

bool SnippetController::insert(const Snippet& snippet) {
    const QTextCursor cursor = editor_->textCursor();
    const int start = editor_->identifierStart(cursor.position());
    const int length = cursor.position() - start;
    const auto typed = QStringView(editor_->currentText()).mid(start, length);
    const bool replace = !cursor.hasSelection() && length > 0 && snippet.trigger.startsWith(typed);
    return expand(snippet, replace ? start : cursor.selectionStart());
}

bool SnippetController::surround(const Snippet& snippet) {
    const QTextCursor cursor = editor_->textCursor();
    const int start = cursor.selectionStart();
    const int length = cursor.selectionEnd() - start;
    if (editor_->isReadOnly() || length <= 0 || length > kMaxSnippetSelection) {
        return false;
    }
    const int line = editor_->document()->findBlock(start).position();
    if (start - line > kMaxSnippetBody) {
        return false;
    }
    const QString& text = editor_->currentText();
    const QString unit = editor_->usesTabs() ? QStringLiteral("\t") : QString(editor_->indentWidth(), u' ');
    const SnippetSelection selected{text.mid(start, length), text.mid(line, start - line), unit};
    return apply(cursor, surroundSnippet(snippet.body, selected));
}

bool SnippetController::expand(const Snippet& snippet, int replaceFrom) {
    QTextCursor cursor = editor_->textCursor();
    if (editor_->isReadOnly() || cursor.block().length() > kMaxSnippetBody) {
        return false;
    }
    const QString indent = leadingWhitespace(cursor.block().text());
    if (!cursor.hasSelection()) {
        cursor.setPosition(replaceFrom, QTextCursor::KeepAnchor);
    }
    return apply(cursor, expandSnippet(snippet.body, indent));
}

bool SnippetController::apply(QTextCursor cursor, const SnippetExpansion& expansion) {
    if (!expansion.valid() || editor_->isReadOnly()) {
        return false;
    }
    finish();
    syncing_ = true;
    cursor.beginEditBlock();
    const int base = cursor.selectionStart();
    cursor.insertText(expansion.text);
    cursor.endEditBlock();
    syncing_ = false;
    insertionStep_ = editor_->document()->availableUndoSteps();
    for (const SnippetField& field : expansion.fields) {
        Field tracked{field.index, {}};
        for (const auto& [from, to] : field.ranges) {
            Occurrence occurrence{QTextCursor(editor_->document()), QTextCursor(editor_->document())};
            occurrence.start.setPosition(base + from);
            occurrence.start.setKeepPositionOnInsert(true);
            occurrence.end.setPosition(base + to);
            tracked.occurrences.append(occurrence);
        }
        fields_.append(tracked);
    }
    selectField(0);
    return true;
}

void SnippetController::selectField(int position) {
    if (position < 0 || position >= fields_.size()) {
        finish();
        return;
    }
    current_ = position;
    const Occurrence& occurrence = fields_[current_].occurrences.first();
    QTextCursor cursor = editor_->textCursor();
    cursor.setPosition(occurrence.start.position());
    cursor.setPosition(occurrence.end.position(), QTextCursor::KeepAnchor);
    editor_->setTextCursor(cursor);
    // 最後一個欄位（$0）只是游標落點：到了就結束 / The last field ($0) is only where the caret ends: arriving finishes.
    if (fields_[current_].index == 0) {
        finish();
        return;
    }
    highlightFields();
}

void SnippetController::syncMirrors(int source) {
    if (syncing_ || !isActive()) {
        return;
    }
    const Field& field = fields_[current_];
    const Occurrence& from = field.occurrences[source];
    const int length = from.end.position() - from.start.position();
    if (length < 0 || length * field.occurrences.size() > kMaxExpandedSnippet) {
        finish();
        return;
    }
    const QString text = editor_->currentText().mid(from.start.position(), length);
    syncing_ = true;
    for (qsizetype i = 0; i < field.occurrences.size(); ++i) {
        const Occurrence& mirror = field.occurrences[i];
        QTextCursor edit(editor_->document());
        edit.setPosition(mirror.start.position());
        edit.setPosition(mirror.end.position(), QTextCursor::KeepAnchor);
        if (i != source && edit.selectedText() != text) {
            edit.beginEditBlock();
            edit.insertText(text);
            edit.endEditBlock();
        }
    }
    syncing_ = false;
    highlightFields();
}

void SnippetController::highlightFields() {
    QList<QTextEdit::ExtraSelection> selections;
    for (const Field& field : std::as_const(fields_)) {
        for (const Occurrence& occurrence : field.occurrences) {
            QTextEdit::ExtraSelection selection;
            selection.cursor = QTextCursor(editor_->document());
            selection.cursor.setPosition(occurrence.start.position());
            selection.cursor.setPosition(occurrence.end.position(), QTextCursor::KeepAnchor);
            selection.format.setUnderlineStyle(QTextCharFormat::SingleUnderline);
            selection.format.setUnderlineColor(currentTheme().accent);
            selections.append(selection);
        }
    }
    editor_->setHighlightLayer(CodeEditor::HighlightLayer::TemplateFields, selections);
}

void SnippetController::finish() {
    if (fields_.isEmpty()) {
        return;
    }
    fields_.clear();
    current_ = 0;
    editor_->setHighlightLayer(CodeEditor::HighlightLayer::TemplateFields, {});
}

}  // namespace je
