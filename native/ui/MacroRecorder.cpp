#include "ui/MacroRecorder.h"

#include "ui/CodeEditor.h"

#include <QCoreApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>

namespace je {

MacroRecorder::MacroRecorder(QObject* parent) : QObject(parent) {}

void MacroRecorder::start(const QList<CodeEditor*>& editors) {
    stop();
    steps_.clear();
    recording_ = true;
    for (CodeEditor* editor : editors) {
        watch(editor);
    }
    emit recordingChanged(true);
}

void MacroRecorder::watch(CodeEditor* editor) {
    if (recording_ && editor != nullptr && !watched_.contains(editor)) {
        editor->installEventFilter(this);
        watched_.append(editor);
    }
}

void MacroRecorder::stop() {
    for (const QPointer<CodeEditor>& editor : std::as_const(watched_)) {
        if (editor != nullptr) {
            editor->removeEventFilter(this);
        }
    }
    watched_.clear();
    if (recording_) {
        recording_ = false;
        emit recordingChanged(false);
    }
}

bool MacroRecorder::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        // 單獨的修飾鍵不算一步 / A modifier key on its own is not a step.
        if (key->key() != Qt::Key_Shift && key->key() != Qt::Key_Control && key->key() != Qt::Key_Alt
            && key->key() != Qt::Key_Meta) {
            steps_.append({key->key(), key->modifiers(), key->text(), false});
        }
    } else if (event->type() == QEvent::InputMethod) {
        const QString committed = static_cast<QInputMethodEvent*>(event)->commitString();
        if (!committed.isEmpty()) {
            steps_.append({0, Qt::NoModifier, committed, true});
        }
    }
    return QObject::eventFilter(watched, event);
}

void MacroRecorder::play(CodeEditor* editor) const {
    if (editor == nullptr) {
        return;
    }
    // 整段播放算一次復原 / The whole playback is one undo step.
    QTextCursor block = editor->textCursor();
    block.beginEditBlock();
    for (const Step& step : steps_) {
        if (step.committed) {
            editor->insertPlainText(step.text);
            continue;
        }
        QKeyEvent press(QEvent::KeyPress, step.key, step.modifiers, step.text);
        QCoreApplication::sendEvent(editor, &press);
        QKeyEvent release(QEvent::KeyRelease, step.key, step.modifiers, step.text);
        QCoreApplication::sendEvent(editor, &release);
    }
    block.endEditBlock();
}

}  // namespace je
