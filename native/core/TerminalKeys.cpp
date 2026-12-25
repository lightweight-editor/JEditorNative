#include "core/TerminalKeys.h"

namespace je {

namespace {

constexpr char kEscape = '\x1b';
constexpr char kDeleteByte = '\x7f';
constexpr char kBackspaceByte = '\x08';
constexpr int kControlMask = 0x1f;

// xterm 的修飾鍵參數：1 + Shift(1) + Alt(2) + Ctrl(4) / xterm's modifier parameter: 1 + Shift(1) + Alt(2) + Ctrl(4).
int modifierParameter(Qt::KeyboardModifiers modifiers) {
    constexpr int kShift = 1;
    constexpr int kAlt = 2;
    constexpr int kControl = 4;
    return 1 + ((modifiers & Qt::ShiftModifier) != 0 ? kShift : 0) + ((modifiers & Qt::AltModifier) != 0 ? kAlt : 0)
           + ((modifiers & Qt::ControlModifier) != 0 ? kControl : 0);
}

char cursorFinal(int key) {
    switch (key) {
    case Qt::Key_Up:
        return 'A';
    case Qt::Key_Down:
        return 'B';
    case Qt::Key_Right:
        return 'C';
    case Qt::Key_Left:
        return 'D';
    case Qt::Key_Home:
        return 'H';
    case Qt::Key_End:
        return 'F';
    default:
        return 0;
    }
}

int tildeCode(int key) {
    switch (key) {
    case Qt::Key_Insert:
        return 2;
    case Qt::Key_Delete:
        return 3;
    case Qt::Key_PageUp:
        return 5;
    case Qt::Key_PageDown:
        return 6;
    case Qt::Key_F5:
        return 15;
    case Qt::Key_F6:
        return 17;
    case Qt::Key_F7:
        return 18;
    case Qt::Key_F8:
        return 19;
    case Qt::Key_F9:
        return 20;
    case Qt::Key_F10:
        return 21;
    case Qt::Key_F11:
        return 23;
    case Qt::Key_F12:
        return 24;
    default:
        return 0;
    }
}

QByteArray functionKey(int key, int modifier, bool applicationCursor) {
    if (const char final = cursorFinal(key)) {
        if (modifier > 1) {
            return QByteArray("\x1b[1;") + QByteArray::number(modifier) + final;
        }
        return QByteArray(applicationCursor ? "\x1bO" : "\x1b[") + final;
    }
    if (const int code = tildeCode(key)) {
        QByteArray bytes = QByteArray("\x1b[") + QByteArray::number(code);
        if (modifier > 1) {
            bytes += ';' + QByteArray::number(modifier);
        }
        return bytes + '~';
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F4) {
        const char final = static_cast<char>('P' + (key - Qt::Key_F1));
        return modifier > 1 ? QByteArray("\x1b[1;") + QByteArray::number(modifier) + final
                            : QByteArray("\x1bO") + final;
    }
    return {};
}

// Ctrl 加某個鍵對應的控制字元，沒有時回傳 -1 / The control character for Ctrl plus a key, or -1.
int controlCharacter(int key) {
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        return (key - Qt::Key_A + 1) & kControlMask;
    }
    switch (key) {
    case Qt::Key_Space:
    case Qt::Key_At:
    case Qt::Key_2:
        return 0;
    case Qt::Key_BracketLeft:
        return kEscape;
    case Qt::Key_Backslash:
        return '\x1c';
    case Qt::Key_BracketRight:
        return '\x1d';
    case Qt::Key_AsciiCircum:
    case Qt::Key_6:
        return '\x1e';
    case Qt::Key_Underscore:
    case Qt::Key_Minus:
        return '\x1f';
    case Qt::Key_Question:
    case Qt::Key_Slash:
        return kDeleteByte;
    default:
        return -1;
    }
}

QByteArray editingKey(int key, Qt::KeyboardModifiers modifiers) {
    const bool control = (modifiers & Qt::ControlModifier) != 0;
    switch (key) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return "\r";
    case Qt::Key_Backspace:
        return QByteArray(1, control ? kBackspaceByte : kDeleteByte);
    case Qt::Key_Tab:
        return "\t";
    case Qt::Key_Backtab:
        return "\x1b[Z";
    case Qt::Key_Escape:
        return QByteArray(1, kEscape);
    default:
        return {};
    }
}

}  // namespace

QByteArray terminalKeyBytes(int key, Qt::KeyboardModifiers modifiers, const QString& text, bool applicationCursor) {
    modifiers &= ~Qt::KeypadModifier;
    const bool control = (modifiers & Qt::ControlModifier) != 0;
    const bool alt = (modifiers & Qt::AltModifier) != 0;
    const QByteArray altPrefix = alt ? QByteArray(1, kEscape) : QByteArray();
    QByteArray bytes = functionKey(key, modifierParameter(modifiers), applicationCursor);
    if (!bytes.isEmpty()) {
        return bytes;
    }
    bytes = editingKey(key, modifiers);
    if (!bytes.isEmpty()) {
        return key == Qt::Key_Backtab || key == Qt::Key_Escape ? bytes : altPrefix + bytes;
    }
    // AltGr 在 Windows 上就是 Ctrl+Alt，有字就送字 / AltGr is Ctrl+Alt on Windows: send the text it produced.
    // 以碼位判斷：表情符號等補充平面字元的第一個 UTF-16 單元是代理碼，本身不算可列印
    // Judge by code point: an emoji's first UTF-16 unit is a surrogate, which alone is not printable.
    const bool pair = text.size() > 1 && text.at(0).isHighSurrogate() && text.at(1).isLowSurrogate();
    const char32_t first = text.isEmpty() ? 0 : pair ? QChar::surrogateToUcs4(text.at(0), text.at(1)) : text.at(0).unicode();
    const bool printable = !text.isEmpty() && QChar::isPrint(first);
    if (control && !(alt && printable)) {
        const int character = controlCharacter(key);
        return character < 0 ? QByteArray() : altPrefix + QByteArray(1, static_cast<char>(character));
    }
    if (!printable) {
        return {};
    }
    return (control ? QByteArray() : altPrefix) + text.toUtf8();
}

QByteArray terminalPasteBytes(const QString& text, bool bracketed) {
    QString normalised = text;
    normalised.replace(QStringLiteral("\r\n"), QStringLiteral("\r"));
    normalised.replace(u'\n', u'\r');
    QByteArray bytes = normalised.toUtf8();
    if (bracketed) {
        // 拿掉所有的 ESC，內容才拼不出結束標記、提早結束貼上模式
        // Every ESC is removed, so the text cannot form an end marker and leave paste mode early.
        bytes.replace("\x1b[201~", "");
        bytes.replace('\x1b', "");
        bytes = "\x1b[200~" + bytes + "\x1b[201~";
    }
    return bytes;
}

}  // namespace je
