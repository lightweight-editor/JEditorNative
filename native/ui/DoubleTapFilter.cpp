#include "ui/DoubleTapFilter.h"

#include <QApplication>
#include <QKeyEvent>
#include <QStyleHints>
#include <QTimer>
#include <QWidget>

namespace je {

namespace {

constexpr int kDoubleShiftMs = 400;

}  // namespace

DoubleTapFilter::DoubleTapFilter(QWidget* window, Modifier modifier)
    : QObject(window), window_(window), key_(modifier == Modifier::Shift ? Qt::Key_Shift : Qt::Key_Control),
      modifier_(modifier == Modifier::Shift ? Qt::ShiftModifier : Qt::ControlModifier),
      detector_(modifier == Modifier::Shift ? kDoubleShiftMs : QGuiApplication::styleHints()->mouseDoubleClickInterval()) {
    clock_.start();
    qApp->installEventFilter(this);
}

DoubleTapFilter::~DoubleTapFilter() {
    qApp->removeEventFilter(this);
}

bool DoubleTapFilter::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    // Qt 可能把按鍵交給快捷鍵，略過 KeyPress。 / Qt may dispatch a shortcut instead of a KeyPress.
    case QEvent::ShortcutOverride:
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
        onKey(*static_cast<QKeyEvent*>(event));
        break;
    case QEvent::Shortcut:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::Wheel:
        detector_.interrupt();
        break;
    case QEvent::WindowDeactivate:
        if (watched == window_) {
            detector_.interrupt();
        }
        break;
    default:
        break;
    }
    return false;
}

void DoubleTapFilter::onKey(const QKeyEvent& key) {
    Qt::KeyboardModifiers others = key.modifiers();
    others.setFlag(modifier_, false);
    if (key.key() != key_ || others != Qt::NoModifier || !eligible()) {
        detector_.interrupt();
        return;
    }
    if (key.type() == QEvent::ShortcutOverride || key.isAutoRepeat()) {
        return;
    }
    const quint64 timestamp = key.timestamp() != 0 ? key.timestamp() : static_cast<quint64>(clock_.elapsed());
    if (key.type() == QEvent::KeyPress) {
        detector_.press(timestamp);
    } else if (detector_.release(timestamp)) {
        QTimer::singleShot(0, this, [this] {
            if (eligible()) {
                emit triggered();
            }
        });
    }
}

bool DoubleTapFilter::eligible() const {
    return QApplication::activeModalWidget() == nullptr && QApplication::activePopupWidget() == nullptr
           && QApplication::activeWindow() == window_;
}

}  // namespace je
