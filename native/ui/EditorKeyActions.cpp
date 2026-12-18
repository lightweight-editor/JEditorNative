#include "ui/EditorKeyActions.h"

#include "core/EditorNavigation.h"
#include "core/TextIndent.h"
#include "ui/CodeEditor.h"
#include "ui/MultiCursor.h"

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTextBlock>

namespace je {

namespace {

bool columnModeOn = false;

}  // namespace

EditorKeyActions::EditorKeyActions(CodeEditor* editor) : QObject(editor), editor_(editor) {
    editor_->installEventFilter(this);
    editor_->viewport()->installEventFilter(this);
}

void EditorKeyActions::setColumnMode(bool on) {
    columnModeOn = on;
}

bool EditorKeyActions::columnMode() {
    return columnModeOn;
}

bool EditorKeyActions::eventFilter(QObject* watched, QEvent* event) {
    if (watched == editor_ && event->type() == QEvent::KeyPress) {
        if (handleKey(static_cast<QKeyEvent*>(event))) {
            return true;
        }
    } else if (watched == editor_->viewport()) {
        const QEvent::Type type = event->type();
        if ((type == QEvent::MouseButtonPress || type == QEvent::MouseMove || type == QEvent::MouseButtonRelease)
            && handleMouse(type, static_cast<QMouseEvent*>(event))) {
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

bool EditorKeyActions::handleKey(QKeyEvent* event) {
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const int key = event->key();
    // 補全清單等彈出視窗開著時不搶按鍵 / Leave keys alone while a popup such as completion is open.
    if (QApplication::activePopupWidget() != nullptr || editor_->multiCursor()->isActive()) {
        return false;
    }
    const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
    // QTextCursor 的編輯不看唯讀旗標，唯讀的編輯器要自己擋下
    // QTextCursor edits ignore the read-only flag, so a read-only editor must refuse Split Line itself.
    if (enter && modifiers == Qt::ControlModifier && !editor_->isReadOnly()) {
        splitLine();
        return true;
    }
    if (key == Qt::Key_Insert && modifiers == Qt::NoModifier) {
        editor_->setOverwriteMode(!editor_->overwriteMode());
        return true;
    }
    if ((key == Qt::Key_Up || key == Qt::Key_Down) && modifiers == Qt::ControlModifier) {
        scrollKeepingCaret(key == Qt::Key_Up ? -1 : 1);
        return true;
    }
    if (key == Qt::Key_M && modifiers == Qt::ControlModifier) {
        editor_->centerCursor();
        return true;
    }
    if (key == Qt::Key_T && modifiers == (Qt::ControlModifier | Qt::ShiftModifier)) {
        emit goToTestRequested();
        return true;
    }
    if (key == Qt::Key_Escape && modifiers == Qt::NoModifier) {
        // 清掉 Highlight Usages in File 的固定標示，事件照樣往下傳 / Clear sticky usages; the event still goes on.
        editor_->setHighlightLayer(CodeEditor::HighlightLayer::StickyUsages, {});
        return false;
    }
    if (key == Qt::Key_Tab && modifiers == Qt::NoModifier) {
        return jumpOutOfClosing();
    }
    return false;
}

void EditorKeyActions::splitLine() {
    // 換行但游標留在原處：後半段移到下一行，縮排和這一行一樣
    // A line break with the caret left where it was: the rest moves to a new line with this line's indent.
    QTextCursor cursor = editor_->textCursor();
    const int position = cursor.selectionStart();
    const QString indent = leadingWhitespace(cursor.block().text());
    cursor.beginEditBlock();
    cursor.removeSelectedText();
    cursor.insertText(u'\n' + indent);
    cursor.endEditBlock();
    cursor.setPosition(position);
    editor_->setTextCursor(cursor);
}

void EditorKeyActions::scrollKeepingCaret(int lines) {
    QScrollBar* bar = editor_->verticalScrollBar();
    bar->setValue(bar->value() + lines);
    // 游標被捲出畫面時拉回可見的第一或最後一行 / A caret scrolled out of view moves to the nearest visible line.
    const QRect caret = editor_->cursorRect();
    const QRect view = editor_->viewport()->rect();
    if (caret.top() < view.top() || caret.bottom() > view.bottom()) {
        const QPoint target(caret.left(), caret.top() < view.top() ? view.top() + 1 : view.bottom() - caret.height());
        QTextCursor cursor = editor_->cursorForPosition(target);
        editor_->setTextCursor(cursor);
    }
}

bool EditorKeyActions::jumpOutOfClosing() {
    QTextCursor cursor = editor_->textCursor();
    if (cursor.hasSelection()) {
        return false;
    }
    const QString rest = cursor.block().text().mid(cursor.positionInBlock());
    if (!canJumpOutOfClosing(rest)) {
        return false;
    }
    cursor.movePosition(QTextCursor::Right);
    editor_->setTextCursor(cursor);
    return true;
}

bool EditorKeyActions::handleMouse(QEvent::Type type, QMouseEvent* event) {
    const bool columnDrag = (event->modifiers() & Qt::AltModifier) != 0 && (event->modifiers() & Qt::ShiftModifier) == 0;
    if (type == QEvent::MouseButtonPress) {
        dragging_ = event->button() == Qt::LeftButton && (columnDrag || (columnModeOn && event->modifiers() == Qt::NoModifier));
        dragStart_ = event->position().toPoint();
        if (dragging_) {
            editor_->multiCursor()->clear();
            editor_->setTextCursor(editor_->cursorForPosition(dragStart_));
        }
        return dragging_;
    }
    if (!dragging_) {
        return false;
    }
    selectColumn(dragStart_, event->position().toPoint());
    if (type == QEvent::MouseButtonRelease) {
        dragging_ = false;
    }
    return true;
}

void EditorKeyActions::selectColumn(const QPoint& from, const QPoint& to) {
    // 每一行從 from.x 選到 to.x；行太短時游標停在行尾 / Each line from from.x to to.x; short lines stop at their end.
    const QTextCursor top = editor_->cursorForPosition(QPoint(from.x(), std::min(from.y(), to.y())));
    const QTextCursor bottom = editor_->cursorForPosition(QPoint(from.x(), std::max(from.y(), to.y())));
    const int firstLine = top.blockNumber();
    const int lastLine = bottom.blockNumber();
    QList<QTextCursor> cursors;
    for (int line = firstLine; line <= lastLine; ++line) {
        const QTextBlock block = editor_->document()->findBlockByNumber(line);
        const int y = editor_->cursorRect(QTextCursor(block)).center().y();
        QTextCursor cursor = editor_->cursorForPosition(QPoint(from.x(), y));
        const QTextCursor end = editor_->cursorForPosition(QPoint(to.x(), y));
        cursor.setPosition(end.position(), QTextCursor::KeepAnchor);
        cursors.append(cursor);
    }
    if (cursors.isEmpty()) {
        return;
    }
    editor_->setTextCursor(cursors.takeLast());
    editor_->multiCursor()->setExtraCursors(cursors);
}

}  // namespace je
