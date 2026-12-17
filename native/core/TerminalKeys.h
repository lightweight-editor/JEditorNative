#pragma once

#include <QByteArray>
#include <QString>
#include <Qt>

namespace je {

/// 一個按鍵要送給終端機程式的位元組（xterm 慣例）；沒有對應時回傳空的。
/// The bytes a key press sends to the terminal program, by xterm conventions; empty when the key
/// sends nothing. applicationCursor is DECCKM (cursor keys as ESC O x).
QByteArray terminalKeyBytes(int key, Qt::KeyboardModifiers modifiers, const QString& text, bool applicationCursor);

/// 貼上的文字：換行改成 Enter（\r），開啟括號貼上模式時前後加上標記，讓殼層不會逐行執行。
/// Pasted text: line breaks become Enter (\r), and with bracketed paste on it is wrapped in markers
/// so the shell does not run it line by line.
QByteArray terminalPasteBytes(const QString& text, bool bracketed);

}  // namespace je
