#include "core/TerminalMouse.h"

#include "core/TerminalKeys.h"

#include <QString>

#include <cstdlib>

namespace je {

namespace {

// 按鈕碼的修飾鍵與移動位元（xterm ctlseqs）/ Modifier and motion bits of the button code (xterm ctlseqs).
constexpr int kShiftBit = 4;
constexpr int kMetaBit = 8;
constexpr int kControlBit = 16;
constexpr int kMotionBit = 32;
// 預設與 urxvt 編碼都把按鈕碼加 32；預設編碼的座標也加 32 並只用一個位元組
// The default and urxvt encodings add 32 to the button code; the default one also adds 32 to each
// coordinate and fits it in one byte.
constexpr int kByteOffset = 32;
constexpr int kLegacyCoordinateLimit = 223;
constexpr int kWheelNotch = 120;

int modifierBits(Qt::KeyboardModifiers modifiers) {
    int bits = 0;
    if ((modifiers & Qt::ShiftModifier) != 0) {
        bits |= kShiftBit;
    }
    if ((modifiers & (Qt::AltModifier | Qt::MetaModifier)) != 0) {
        bits |= kMetaBit;
    }
    if ((modifiers & Qt::ControlModifier) != 0) {
        bits |= kControlBit;
    }
    return bits;
}

int buttonCode(const TerminalMouseEvent& event, MouseTracking tracking, MouseEncoding encoding) {
    // 舊編碼的放開不知道是哪個按鈕，一律是 3；SGR 用結尾的 m 表示放開並保留按鈕
    // Legacy encodings cannot say which button was released and send 3; SGR keeps the button and
    // marks the release with a final m.
    int code = event.action == MouseAction::Release && encoding != MouseEncoding::Sgr ? kMouseNoButton : event.button;
    if (event.action == MouseAction::Motion) {
        code += kMotionBit;
    }
    if (tracking != MouseTracking::X10) {
        code |= modifierBits(event.modifiers);
    }
    return code;
}

QByteArray legacyBytes(int code, int column, int row) {
    if (column > kLegacyCoordinateLimit || row > kLegacyCoordinateLimit) {
        return {};
    }
    QByteArray bytes("\x1b[M");
    bytes += static_cast<char>(code + kByteOffset);
    bytes += static_cast<char>(column + kByteOffset);
    bytes += static_cast<char>(row + kByteOffset);
    return bytes;
}

}  // namespace

int mouseButtonCode(Qt::MouseButton button) {
    switch (button) {
    case Qt::LeftButton:
        return kMouseLeft;
    case Qt::MiddleButton:
        return kMouseMiddle;
    case Qt::RightButton:
        return kMouseRight;
    default:
        return -1;
    }
}

int heldMouseButton(Qt::MouseButtons buttons) {
    for (const Qt::MouseButton button : {Qt::LeftButton, Qt::MiddleButton, Qt::RightButton}) {
        if ((buttons & button) != 0) {
            return mouseButtonCode(button);
        }
    }
    return kMouseNoButton;
}

bool mouseTrackingReports(MouseTracking tracking, MouseAction action, int button) {
    const bool wheel = button >= kMouseWheelUp;
    // 滾輪只有「按下」，沒有放開或拖曳 / The wheel only "presses"; it is never released or dragged.
    if (wheel && action != MouseAction::Press) {
        return false;
    }
    switch (tracking) {
    case MouseTracking::Off:
        return false;
    case MouseTracking::X10:
        return action == MouseAction::Press;
    case MouseTracking::Press:
        return action != MouseAction::Motion;
    case MouseTracking::ButtonMotion:
        return action != MouseAction::Motion || button != kMouseNoButton;
    case MouseTracking::AnyMotion:
        return true;
    }
    return false;
}

QByteArray encodeMouseEvent(const TerminalMouseEvent& event, MouseTracking tracking, MouseEncoding encoding) {
    if (!mouseTrackingReports(tracking, event.action, event.button) || event.column < 0 || event.row < 0) {
        return {};
    }
    const int code = buttonCode(event, tracking, encoding);
    const int column = event.column + 1;
    const int row = event.row + 1;
    const QByteArray position = ';' + QByteArray::number(column) + ';' + QByteArray::number(row);
    switch (encoding) {
    case MouseEncoding::Sgr:
        return "\x1b[<" + QByteArray::number(code) + position + (event.action == MouseAction::Release ? 'm' : 'M');
    case MouseEncoding::Urxvt:
        return "\x1b[" + QByteArray::number(code + kByteOffset) + position + 'M';
    case MouseEncoding::Default:
        break;
    }
    return legacyBytes(code, column, row);
}

QByteArray focusReportBytes(bool focused) {
    return focused ? QByteArrayLiteral("\x1b[I") : QByteArrayLiteral("\x1b[O");
}

bool mouseGoesToProgram(MouseTracking tracking, Qt::KeyboardModifiers modifiers) {
    return tracking != MouseTracking::Off && (modifiers & Qt::ShiftModifier) == 0;
}

QByteArray alternateScrollBytes(int lines, bool applicationCursor) {
    const QByteArray arrow =
        terminalKeyBytes(lines > 0 ? Qt::Key_Up : Qt::Key_Down, Qt::NoModifier, QString(), applicationCursor);
    return arrow.repeated(std::abs(lines));
}

int takeWheelSteps(int& accumulated, int angleDelta) {
    // 換方向時丟掉前一個方向的零頭，免得第一格沒反應 / A change of direction drops the old remainder.
    if ((accumulated > 0 && angleDelta < 0) || (accumulated < 0 && angleDelta > 0)) {
        accumulated = 0;
    }
    accumulated += angleDelta;
    const int steps = accumulated / kWheelNotch;
    accumulated -= steps * kWheelNotch;
    return steps;
}

}  // namespace je
