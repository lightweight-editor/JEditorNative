#include "ui/PythonTypingAssist.h"

#include "core/Settings.h"
#include "syntax/PythonEditing.h"
#include "ui/CodeEditor.h"

#include <QKeyEvent>
#include <QTextBlock>

namespace je {

namespace {

constexpr char kDocstringFormatKey[] = "python/docstringFormat";

}  // namespace

PythonTypingAssist::PythonTypingAssist(CodeEditor* editor) : QObject(editor), editor_(editor) {
    editor_->installEventFilter(this);
    connect(editor_, &CodeEditor::typed, this, &PythonTypingAssist::onTyped);
}

void PythonTypingAssist::onTyped(const QString& text) {
    if (text != u"(" || editor_->languageId() != "python") {
        return;
    }
    QTextCursor cursor = editor_->textCursor();
    const QString parameter = pythonMethodFirstParameter(editor_->currentText(), cursor.position());
    if (!parameter.isEmpty()) {
        cursor.insertText(parameter);
        editor_->setTextCursor(cursor);
    }
}

bool PythonTypingAssist::expandDocstring() {
    const QString style = openSettings()->value(QLatin1StringView(kDocstringFormatKey), QStringLiteral("rest")).toString();
    const std::optional<IntentionOffer> stub = docstringOnEnter(editor_->currentText(), editor_->textCursor().position(), style);
    if (!stub || stub->edits.isEmpty()) {
        return false;
    }
    const SourceEdit& edit = stub->edits.first();
    QTextCursor cursor(editor_->document());
    cursor.beginEditBlock();
    cursor.setPosition(edit.start);
    cursor.setPosition(edit.end, QTextCursor::KeepAnchor);
    cursor.insertText(edit.text);
    cursor.endEditBlock();
    cursor.setPosition(stub->caret);
    editor_->setTextCursor(cursor);
    return true;
}

bool PythonTypingAssist::eventFilter(QObject* watched, QEvent* event) {
    if (watched == editor_ && event->type() == QEvent::KeyPress && editor_->languageId() == "python") {
        const auto* key = static_cast<QKeyEvent*>(event);
        const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
        if (enter && key->modifiers() == Qt::NoModifier && !editor_->textCursor().hasSelection()
            && editor_->textCursor().block().text().trimmed().startsWith(QStringLiteral("\"\"\"")) && expandDocstring()) {
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

}  // namespace je
