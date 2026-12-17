#include "ui/MultiCursor.h"

#include "ui/Theme.h"

#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextDocument>

#include <algorithm>

namespace je {

namespace {

constexpr int kCaretWidth = 2;
constexpr int kIndentWidth = 4;
// 額外選取畫在文字上面，用半透明才看得到字 / Extra selections are painted over the text, so they are translucent.
constexpr int kSelectionAlpha = 140;

bool isPrintable(const QKeyEvent* event) {
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~(Qt::ShiftModifier | Qt::KeypadModifier);
    return modifiers == Qt::NoModifier && !event->text().isEmpty() && event->text()[0].isPrint();
}

}  // namespace

MultiCursor::MultiCursor(QPlainTextEdit* editor) : QObject(editor), editor_(editor) {}

QList<QTextCursor> MultiCursor::allCursors() const {
    QList<QTextCursor> cursors = extra_;
    cursors.prepend(editor_->textCursor());
    return cursors;
}

void MultiCursor::setExtraCursors(const QList<QTextCursor>& cursors) {
    extra_ = cursors;
    removeDuplicates();
    editor_->viewport()->update();
}

void MultiCursor::clear() {
    if (!extra_.isEmpty()) {
        extra_.clear();
        editor_->viewport()->update();
    }
}

bool MultiCursor::selectWordIfNeeded() {
    QTextCursor main = editor_->textCursor();
    if (main.hasSelection()) {
        return false;
    }
    main.select(QTextCursor::WordUnderCursor);
    if (main.hasSelection()) {
        editor_->setTextCursor(main);
    }
    return true;
}

void MultiCursor::addNextOccurrence() {
    if (selectWordIfNeeded()) {
        return;
    }
    const QString text = editor_->textCursor().selectedText();
    const QTextCursor from = extra_.isEmpty() ? editor_->textCursor() : extra_.last();
    QTextDocument* document = editor_->document();
    QTextCursor found = document->find(text, from.selectionEnd(), QTextDocument::FindCaseSensitively);
    if (found.isNull()) {
        // 到結尾就從頭再找，像 PyCharm / Wrap to the top at the end, as PyCharm does.
        found = document->find(text, 0, QTextDocument::FindCaseSensitively);
    }
    const auto same = [&found](const QTextCursor& cursor) { return cursor.selectionStart() == found.selectionStart(); };
    const QList<QTextCursor> cursors = allCursors();
    if (found.isNull() || std::any_of(cursors.cbegin(), cursors.cend(), same)) {
        return;
    }
    extra_.append(found);
    reveal(found);
    editor_->viewport()->update();
}

void MultiCursor::removeLastOccurrence() {
    if (!extra_.isEmpty()) {
        extra_.removeLast();
        editor_->viewport()->update();
    }
}

void MultiCursor::selectAllOccurrences() {
    selectWordIfNeeded();
    const QTextCursor main = editor_->textCursor();
    const QString text = main.selectedText();
    if (text.isEmpty()) {
        return;
    }
    extra_.clear();
    QTextDocument* document = editor_->document();
    for (QTextCursor found = document->find(text, 0, QTextDocument::FindCaseSensitively); !found.isNull();
         found = document->find(text, found.selectionEnd(), QTextDocument::FindCaseSensitively)) {
        if (found.selectionStart() != main.selectionStart()) {
            extra_.append(found);
        }
    }
    editor_->viewport()->update();
}

void MultiCursor::toggleCaretAt(int position) {
    const qsizetype before = extra_.size();
    extra_.removeIf([position](const QTextCursor& cursor) { return cursor.position() == position; });
    if (extra_.size() == before && editor_->textCursor().position() != position) {
        QTextCursor cursor(editor_->document());
        cursor.setPosition(position);
        extra_.append(cursor);
    }
    editor_->viewport()->update();
}

void MultiCursor::applyToAll(const std::function<void(QTextCursor&)>& operation) {
    // 文件層級的編輯區塊：所有游標的修改合成一次復原 / A document-wide edit block: one undo for every caret.
    QTextCursor main = editor_->textCursor();
    main.beginEditBlock();
    for (QTextCursor& cursor : extra_) {
        operation(cursor);
    }
    operation(main);
    main.endEditBlock();
    editor_->setTextCursor(main);
    removeDuplicates();
    editor_->viewport()->update();
}

void MultiCursor::removeDuplicates() {
    const int mainPosition = editor_->textCursor().position();
    QList<QTextCursor> unique;
    for (const QTextCursor& cursor : std::as_const(extra_)) {
        const bool taken = cursor.position() == mainPosition
                           || std::any_of(unique.cbegin(), unique.cend(),
                                          [&cursor](const QTextCursor& other) { return other.position() == cursor.position(); });
        if (!taken) {
            unique.append(cursor);
        }
    }
    extra_ = unique;
}

bool MultiCursor::moveAll(QKeyEvent* event) {
    static const QHash<int, QTextCursor::MoveOperation> moves = {
        {Qt::Key_Left, QTextCursor::Left},       {Qt::Key_Right, QTextCursor::Right},
        {Qt::Key_Up, QTextCursor::Up},           {Qt::Key_Down, QTextCursor::Down},
        {Qt::Key_Home, QTextCursor::StartOfBlock}, {Qt::Key_End, QTextCursor::EndOfBlock},
    };
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    if (!moves.contains(event->key()) || (modifiers != Qt::NoModifier && modifiers != Qt::ShiftModifier)) {
        return false;
    }
    const QTextCursor::MoveMode mode = modifiers == Qt::ShiftModifier ? QTextCursor::KeepAnchor : QTextCursor::MoveAnchor;
    const QTextCursor::MoveOperation operation = moves.value(event->key());
    for (QTextCursor& cursor : extra_) {
        cursor.movePosition(operation, mode);
    }
    QTextCursor main = editor_->textCursor();
    main.movePosition(operation, mode);
    editor_->setTextCursor(main);
    removeDuplicates();
    editor_->viewport()->update();
    return true;
}

bool MultiCursor::clipboardKey(QKeyEvent* event) {
    if (event->matches(QKeySequence::Copy) || event->matches(QKeySequence::Cut)) {
        QStringList parts;
        QList<QTextCursor> cursors = allCursors();
        std::sort(cursors.begin(), cursors.end(), [](const QTextCursor& a, const QTextCursor& b) { return a.position() < b.position(); });
        for (const QTextCursor& cursor : cursors) {
            parts.append(cursor.selectedText().replace(QChar::ParagraphSeparator, u'\n'));
        }
        QGuiApplication::clipboard()->setText(parts.join(u'\n'));
        if (event->matches(QKeySequence::Cut)) {
            applyToAll([](QTextCursor& cursor) { cursor.removeSelectedText(); });
        }
        return true;
    }
    if (event->matches(QKeySequence::Paste)) {
        // 行數和游標數一樣時一個游標貼一行，否則每個游標都貼整段
        // With as many lines as carets, each caret gets one line; otherwise every caret gets it all.
        const QString text = QGuiApplication::clipboard()->text();
        const QStringList lines = text.split(u'\n');
        QList<QTextCursor*> ordered;
        QTextCursor main = editor_->textCursor();
        ordered.append(&main);
        for (QTextCursor& cursor : extra_) {
            ordered.append(&cursor);
        }
        std::sort(ordered.begin(), ordered.end(), [](const QTextCursor* a, const QTextCursor* b) { return a->position() < b->position(); });
        const bool distribute = lines.size() == ordered.size();
        main.beginEditBlock();
        for (qsizetype i = 0; i < ordered.size(); ++i) {
            ordered[i]->insertText(distribute ? lines[i] : text);
        }
        main.endEditBlock();
        editor_->setTextCursor(main);
        editor_->viewport()->update();
        return true;
    }
    return false;
}

bool MultiCursor::handleKey(QKeyEvent* event) {
    if (!isActive()) {
        return false;
    }
    const int key = event->key();
    if (key == Qt::Key_Escape) {
        clear();
        return true;
    }
    if (clipboardKey(event) || moveAll(event)) {
        return true;
    }
    if (key == Qt::Key_Backspace && (event->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier) {
        applyToAll([](QTextCursor& cursor) { cursor.hasSelection() ? cursor.removeSelectedText() : cursor.deletePreviousChar(); });
        return true;
    }
    if (key == Qt::Key_Delete && (event->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier) {
        applyToAll([](QTextCursor& cursor) { cursor.hasSelection() ? cursor.removeSelectedText() : cursor.deleteChar(); });
        return true;
    }
    if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        applyToAll([](QTextCursor& cursor) { cursor.insertText(QStringLiteral("\n")); });
        return true;
    }
    if (key == Qt::Key_Tab && event->modifiers() == Qt::NoModifier) {
        applyToAll([](QTextCursor& cursor) { cursor.insertText(QString(kIndentWidth, u' ')); });
        return true;
    }
    if (isPrintable(event)) {
        const QString text = event->text();
        applyToAll([&text](QTextCursor& cursor) { cursor.insertText(text); });
        return true;
    }
    return false;
}

void MultiCursor::reveal(const QTextCursor& cursor) {
    const QRect rect = editor_->cursorRect(cursor);
    if (editor_->viewport()->rect().contains(rect)) {
        return;
    }
    // QPlainTextEdit 的垂直捲軸以行為單位 / QPlainTextEdit's vertical scroll bar counts lines.
    QScrollBar* bar = editor_->verticalScrollBar();
    const int visibleLines = std::max(1, editor_->viewport()->height() / std::max(1, editor_->fontMetrics().height()));
    bar->setValue(cursor.block().firstLineNumber() - visibleLines / 2);
}

void MultiCursor::paintSelection(QPainter& painter, const QTextCursor& cursor) const {
    if (!cursor.hasSelection()) {
        return;
    }
    QTextCursor walker(editor_->document());
    walker.setPosition(cursor.selectionStart());
    const int end = cursor.selectionEnd();
    // 一行一行畫：每段從起點畫到這一行的結尾或選取的結尾
    // Line by line: each piece runs from its start to the end of the line or of the selection.
    while (walker.position() < end) {
        QTextCursor lineEnd = walker;
        lineEnd.movePosition(QTextCursor::EndOfBlock);
        const int stop = std::min(end, lineEnd.position());
        QTextCursor stopCursor = walker;
        stopCursor.setPosition(stop);
        const QRect from = editor_->cursorRect(walker);
        const QRect to = editor_->cursorRect(stopCursor);
        QColor colour = darkTheme().selection;
        colour.setAlpha(kSelectionAlpha);
        painter.fillRect(QRect(from.topLeft(), QPoint(std::max(to.left(), from.left() + kCaretWidth), from.bottom())), colour);
        if (!walker.movePosition(QTextCursor::NextBlock)) {
            break;
        }
    }
}

void MultiCursor::paint(QPainter& painter) const {
    for (const QTextCursor& cursor : extra_) {
        paintSelection(painter, cursor);
    }
    for (const QTextCursor& cursor : extra_) {
        const QRect rect = editor_->cursorRect(cursor);
        painter.fillRect(QRect(rect.left(), rect.top(), kCaretWidth, rect.height()), darkTheme().foreground);
    }
}

}  // namespace je
