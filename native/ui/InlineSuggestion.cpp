#include "ui/InlineSuggestion.h"

#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/Theme.h"

#include <QKeyEvent>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>

#include <utility>

namespace je {

InlineSuggestion::InlineSuggestion(CodeEditor* editor) : QObject(editor), editor_(editor) {
    editor->installEventFilter(this);
    editor->viewport()->installEventFilter(this);
    connect(editor->mirror(), &DocumentMirror::changed, this, [this](const DocumentChange& change) {
        onTextChanged(change.position, change.removedText, change.insertedText);
    });
    connect(editor->mirror(), &DocumentMirror::reset, this, &InlineSuggestion::dismiss);
    connect(editor, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        const QTextCursor caret = editor_->textCursor();
        if (!code_.isEmpty() && (caret.hasSelection() || caret.position() != anchor_.position())) {
            dismiss();
        }
    });
}

InlineSuggestion* InlineSuggestion::of(CodeEditor* editor) {
    auto* suggestion = editor->findChild<InlineSuggestion*>(Qt::FindDirectChildrenOnly);
    return suggestion != nullptr ? suggestion : new InlineSuggestion(editor);
}

bool InlineSuggestion::offer(CodeEditor* editor, int revision, int position, const QString& code) {
    if (editor == nullptr || code.isEmpty() || editor->textRevision() != revision ||
        editor->textCursor().position() != position) {
        return false;
    }
    of(editor)->show(code);
    return true;
}

void InlineSuggestion::show(const QString& code) {
    dismiss();
    if (code.isEmpty() || editor_->isReadOnly()) {
        return;
    }
    QTextCursor caret = editor_->textCursor();
    caret.clearSelection();
    editor_->setTextCursor(caret);
    code_ = code;
    anchor_ = caret;
    paintInto(anchor_.block(), anchor_.positionInBlock());
    editor_->ensureCursorVisible();
}

void InlineSuggestion::accept() {
    const QString code = code_;
    dismiss();
    if (!code.isEmpty()) {
        editor_->textCursor().insertText(code);
        editor_->ensureCursorVisible();
    }
}

void InlineSuggestion::acceptWord() {
    static const QRegularExpression word(QStringLiteral("^\\s*(?:\\w+|[^\\w\\s]+)"),
                                         QRegularExpression::UseUnicodePropertiesOption);
    const QString next = word.match(code_).captured();
    if (next.isEmpty() || next == code_) {
        accept();
        return;
    }
    // 插入的文字和建議相同，onTextChanged 會留下其餘的部分 / The text matches the suggestion, so onTextChanged keeps
    // the rest of it.
    editor_->textCursor().insertText(next);
}

void InlineSuggestion::dismiss() {
    if (std::exchange(code_, {}).isEmpty()) {
        return;
    }
    eraseFrom(anchor_.block());
    shown_.clear();
}

void InlineSuggestion::onTextChanged(int position, const QString& removed, const QString& inserted) {
    if (code_.isEmpty()) {
        return;
    }
    // 換行會把原本那一行的版面留在前一行，所以編輯開始的那一行也要清 / A line break leaves the old layout on the line
    // before, so clear the line where the edit began as well.
    eraseFrom(editor_->document()->findBlock(position));
    eraseFrom(anchor_.block());
    shown_.clear();
    const bool typedAlong = removed.isEmpty() && position + inserted.size() == anchor_.position() &&
                            code_.size() > inserted.size() && code_.startsWith(inserted);
    if (!typedAlong) {
        code_.clear();
        return;
    }
    code_.remove(0, inserted.size());
    paintInto(anchor_.block(), anchor_.positionInBlock());
}

void InlineSuggestion::paintInto(const QTextBlock& block, int position) {
    QTextLayout* layout = block.layout();
    shown_ = code_;
    shown_.replace(u'\n', QChar::LineSeparator);
    const int length = static_cast<int>(shown_.size());
    // 版面的格式範圍以包含 preedit 的位置計算，後面的上色要往後移
    // Layout formats count the preedit text, so the colours after it move along.
    QList<QTextLayout::FormatRange> formats = layout->formats();
    for (QTextLayout::FormatRange& range : formats) {
        if (range.start >= position) {
            range.start += length;
        } else if (range.start + range.length > position) {
            range.length += length;
        }
    }
    QTextCharFormat grey;
    grey.setForeground(darkTheme().mutedForeground);
    formats.append({position, length, grey});
    layout->setPreeditArea(position, shown_);
    layout->setFormats(formats);
    editor_->document()->markContentsDirty(block.position(), block.length());
}

void InlineSuggestion::eraseFrom(const QTextBlock& block) {
    QTextLayout* layout = block.isValid() ? block.layout() : nullptr;
    if (layout == nullptr || shown_.isEmpty() || layout->preeditAreaText() != shown_) {
        return;
    }
    const int position = layout->preeditAreaPosition();
    const int length = static_cast<int>(shown_.size());
    QList<QTextLayout::FormatRange> formats = layout->formats();
    formats.removeIf([=](const QTextLayout::FormatRange& range) {
        return range.start >= position && range.start + range.length <= position + length;
    });
    for (QTextLayout::FormatRange& range : formats) {
        if (range.start >= position + length) {
            range.start -= length;
        } else if (range.start + range.length >= position + length) {
            range.length -= length;
        }
    }
    layout->setPreeditArea(-1, {});
    layout->setFormats(formats);
    editor_->document()->markContentsDirty(block.position(), block.length());
}

bool InlineSuggestion::handleKey(const QKeyEvent* event) {
    const QKeyCombination key = event->keyCombination();
    if (key == QKeyCombination(Qt::Key_Tab)) {
        accept();
    } else if (key == (Qt::CTRL | Qt::Key_Right)) {
        acceptWord();
    } else if (key == QKeyCombination(Qt::Key_Escape)) {
        dismiss();
    } else {
        return false;
    }
    return true;
}

bool InlineSuggestion::eventFilter(QObject* watched, QEvent* event) {
    if (code_.isEmpty()) {
        return false;
    }
    switch (event->type()) {
    case QEvent::ShortcutOverride: {
        // 先攔下這幾個鍵，否則視窗的快捷鍵會搶走 / Claim these keys before a window shortcut takes them.
        const QKeyCombination key = static_cast<QKeyEvent*>(event)->keyCombination();
        if (key == QKeyCombination(Qt::Key_Tab) || key == (Qt::CTRL | Qt::Key_Right) || key == QKeyCombination(Qt::Key_Escape)) {
            event->accept();
            return true;
        }
        return false;
    }
    case QEvent::KeyPress:
        return watched == editor_ && handleKey(static_cast<QKeyEvent*>(event));
    case QEvent::InputMethod:
    case QEvent::MouseButtonPress:
        // 輸入法用同一個區域，點擊位置也以原本的版面計算 / Input methods use the same area, and a click is placed by
        // the plain layout.
        dismiss();
        return false;
    default:
        return false;
    }
}

}  // namespace je
