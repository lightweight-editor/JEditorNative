#pragma once

#include <QByteArray>
#include <QString>
#include <Qt>

namespace je {

/// 一個按鍵要送給終端機程式的位元組（xterm 慣例）；沒有對應時回傳空的。
/// The bytes a key press sends to the terminal program, by xterm conventions; empty when the key
/// sends nothing. applicationCursor is DECCKM (cursor keys as ESC O x).
QByteArray terminalKeyBytes(int key, Qt::KeyboardModifiers modifiers, const QString& text, bool applicationCursor);

QString terminalPasteText(QString text, bool bracketed);

/// 貼上的文字：換行改成 Enter（\r），開啟括號貼上模式時前後加上標記，讓殼層不會逐行執行。
/// Pasted text: line breaks become Enter (\r), and with bracketed paste on it is wrapped in markers
/// so the shell does not run it line by line.
QByteArray terminalPasteBytes(const QString& text, bool bracketed);

/// 拖進終端機的檔案要貼上的文字：需要時照這個殼層的規則加引號，WSL 裡換成它看得到的路徑。shell 是終端機執行的程式，可以是空的。
/// 名稱裡有控制字元時回傳空的，因為換行會變成執行。
/// What a file dropped on a terminal is pasted as: quoted by the rules of its shell where needed, and for WSL the path as seen
/// inside it. shell is the program that the terminal runs and may be empty. Returns nothing for a name with control characters,
/// since a line break would run it.
QString droppedPathText(const QString& path, const QString& shell);

}  // namespace je
