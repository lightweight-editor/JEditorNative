#include "ui/TextActions.h"

#include "core/JsonFormat.h"
#include "core/SelectionRanges.h"
#include "core/TextTransforms.h"
#include "syntax/SyntaxSelection.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"

#include <QInputDialog>
#include <QMessageBox>
#include <QPoint>
#include <QTextBlock>
#include <QToolTip>
#include <QVariant>

namespace je::text_actions {

namespace {

constexpr char kSelectionStack[] = "jeSelectionStack";
constexpr char kStackTip[] = "jeSelectionTip";

QTextCursor scopedCursor(CodeEditor* editor, Scope scope) {
    QTextCursor cursor = editor->textCursor();
    if (cursor.hasSelection()) {
        return cursor;
    }
    switch (scope) {
    case Scope::SelectionOrLine:
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        break;
    case Scope::SelectionOrWord:
        cursor.setPosition(editor->identifierStart(cursor.position()));
        cursor.setPosition(cursor.position() + static_cast<int>(editor->wordAt(editor->textCursor()).size()),
                           QTextCursor::KeepAnchor);
        break;
    case Scope::SelectionOrDocument:
        cursor.select(QTextCursor::Document);
        break;
    }
    return cursor;
}

// QTextCursor::selectedText 用 U+2029 當換行 / selectedText uses U+2029 for line breaks.
QString plainSelection(const QTextCursor& cursor) {
    return cursor.selectedText().replace(QChar::ParagraphSeparator, u'\n').replace(QChar::LineSeparator, u'\n');
}

void replaceSelection(CodeEditor* editor, QTextCursor cursor, const QString& text) {
    const int start = cursor.selectionStart();
    cursor.beginEditBlock();
    cursor.insertText(text);
    cursor.endEditBlock();
    cursor.setPosition(start);
    cursor.setPosition(start + static_cast<int>(text.size()), QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
}

QList<TextRange> candidateRanges(CodeEditor* editor, int start, int end) {
    QList<TextRange> ranges = enclosingRanges(editor->currentText(), start, end);
    if (editor->syntaxTree() != nullptr) {
        ranges.append(syntaxRanges(editor->syntaxTree()->tree(), start, end));
    }
    ranges.removeIf([start, end](const TextRange& range) {
        return range.start > start || range.end < end || (range.start == start && range.end == end);
    });
    std::sort(ranges.begin(), ranges.end(), [](const TextRange& left, const TextRange& right) {
        return left.end - left.start < right.end - right.start;
    });
    return ranges;
}

}  // namespace

void apply(CodeEditor* editor, Scope scope, const Transform& transform) {
    if (editor == nullptr) {
        return;
    }
    const QTextCursor cursor = scopedCursor(editor, scope);
    const std::optional<QString> result = transform(plainSelection(cursor));
    if (!result) {
        QToolTip::showText(editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()),
                           QObject::tr("The selected text cannot be converted"), editor);
        return;
    }
    if (*result != plainSelection(cursor)) {
        replaceSelection(editor, cursor, *result);
    }
}

void extendSelection(CodeEditor* editor) {
    QTextCursor cursor = editor->textCursor();
    const QList<TextRange> ranges = candidateRanges(editor, cursor.selectionStart(), cursor.selectionEnd());
    if (ranges.isEmpty()) {
        return;
    }
    // 記下每一步，Shrink 才能原路退回；選取被別的方式改過時重來
    // Remember each step so Shrink can retrace them; start over when the selection changed otherwise.
    QVariantList stack = editor->property(kSelectionStack).toList();
    const QPoint current(cursor.selectionStart(), cursor.selectionEnd());
    if (editor->property(kStackTip).toPoint() != current) {
        stack.clear();
    }
    stack.append(QPoint(cursor.anchor(), cursor.position()));
    cursor.setPosition(ranges.first().start);
    cursor.setPosition(ranges.first().end, QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
    editor->setProperty(kSelectionStack, stack);
    editor->setProperty(kStackTip, QPoint(ranges.first().start, ranges.first().end));
}

void shrinkSelection(CodeEditor* editor) {
    QTextCursor cursor = editor->textCursor();
    QVariantList stack = editor->property(kSelectionStack).toList();
    if (stack.isEmpty() || editor->property(kStackTip).toPoint() != QPoint(cursor.selectionStart(), cursor.selectionEnd())) {
        return;
    }
    const QPoint previous = stack.takeLast().toPoint();
    cursor.setPosition(previous.x());
    cursor.setPosition(previous.y(), QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
    editor->setProperty(kSelectionStack, stack);
    editor->setProperty(kStackTip, QPoint(cursor.selectionStart(), cursor.selectionEnd()));
}

void incrementNumber(CodeEditor* editor, int delta) {
    QTextCursor cursor = editor->textCursor();
    const QTextBlock block = cursor.block();
    const std::optional<text::NumberEdit> edit = text::incrementNumberAt(block.text(), cursor.positionInBlock(), delta);
    if (!edit) {
        return;
    }
    QTextCursor line(block);
    line.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    line.beginEditBlock();
    line.insertText(edit->line);
    line.endEditBlock();
    line.setPosition(block.position() + edit->end);
    editor->setTextCursor(line);
}

void showStatistics(CodeEditor* editor, QWidget* parent) {
    const QTextCursor cursor = editor->textCursor();
    const bool selection = cursor.hasSelection();
    const text::TextStatistics stats = text::statistics(selection ? plainSelection(cursor) : editor->currentText());
    QMessageBox::information(parent, QObject::tr("Statistics"),
                             QObject::tr("%1\n\nLines: %2\nWords: %3\nCharacters: %4\nCharacters (no spaces): %5")
                                 .arg(selection ? QObject::tr("Selection") : QObject::tr("Whole document"))
                                 .arg(stats.lines)
                                 .arg(stats.words)
                                 .arg(stats.characters)
                                 .arg(stats.nonSpaceCharacters));
}

void alignByDelimiter(CodeEditor* editor, QWidget* parent) {
    bool accepted = false;
    const QString delimiter = QInputDialog::getText(parent, QObject::tr("Align by Delimiter"), QObject::tr("Delimiter:"),
                                                    QLineEdit::Normal, QStringLiteral("="), &accepted);
    if (accepted && !delimiter.isEmpty()) {
        apply(editor, Scope::SelectionOrDocument,
              [delimiter](const QString& text) { return std::optional<QString>(text::alignByDelimiter(text, delimiter)); });
    }
}

bool reformatJson(CodeEditor* editor, QString* error) {
    const std::optional<QString> formatted = formatJson(editor->currentText(), CodeEditor::kIndentWidth, error);
    if (!formatted) {
        return false;
    }
    editor->replaceAllText(*formatted);
    return true;
}

}  // namespace je::text_actions
