#include "ui/InputMethodCaret.h"

#include <QApplication>
#include <QInputMethodEvent>

#include <algorithm>

namespace je {

namespace {

bool isCaret(const QInputMethodEvent::Attribute& attribute) {
    return attribute.type == QInputMethodEvent::Cursor;
}

bool losesTheCaret(const QInputMethodEvent& event) {
    const bool composing = !event.preeditString().isEmpty();
    return std::ranges::any_of(event.attributes(), [composing](const QInputMethodEvent::Attribute& attribute) {
        return isCaret(attribute) && (!composing || attribute.length < 1);
    });
}

}  // namespace

InputMethodCaret::InputMethodCaret(QApplication& app) : QObject(&app) {
    app.installEventFilter(this);
}

// Qt 的文字元件會一直記著輸入法給的游標屬性。送出文字的事件若還帶著組字時的位置，或要求隱藏游標，游標就從此不畫，移動、
// 打字、點擊都不會回來。沒有組字文字時這個屬性沒有意義，所以拿掉；組字時一律顯示游標，才看得出打到哪裡。改好的事件重新
// 送給同一個元件，它不再需要修改，所以不會重複。
// Qt's text widgets keep the caret attribute of an input method. When the event that commits the text still carries the
// composition's position, or asks to hide the caret, the caret is never painted again, whatever is moved, typed or clicked.
// Without composed text the attribute means nothing, so it is dropped; while composing, the caret always shows where one
// is. The corrected event is sent to the same widget; it needs no correction, so this happens once.
bool InputMethodCaret::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::InputMethod) {
        return false;
    }
    const auto& original = *static_cast<QInputMethodEvent*>(event);
    if (!losesTheCaret(original)) {
        return false;
    }
    const bool composing = !original.preeditString().isEmpty();
    QList<QInputMethodEvent::Attribute> attributes;
    for (const QInputMethodEvent::Attribute& attribute : original.attributes()) {
        if (!isCaret(attribute)) {
            attributes.append(attribute);
        } else if (composing) {
            attributes.append({QInputMethodEvent::Cursor, attribute.start, std::max(1, attribute.length), attribute.value});
        }
    }
    QInputMethodEvent shown(original.preeditString(), attributes);
    shown.setCommitString(original.commitString(), original.replacementStart(), original.replacementLength());
    QCoreApplication::sendEvent(watched, &shown);
    event->setAccepted(shown.isAccepted());
    return true;
}

}  // namespace je
