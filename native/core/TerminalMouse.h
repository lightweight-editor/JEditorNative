#pragma once

#include <QByteArray>
#include <QtGlobal>
#include <Qt>

namespace je {

/// 程式要求的滑鼠回報模式（DECSET 9、1000、1002、1003）。
/// The mouse reporting a program asked for (DECSET 9, 1000, 1002, 1003).
enum class MouseTracking : quint8 {
    Off,
    X10,           // 9：只回報按下，不帶修飾鍵 / 9: presses only, without modifiers
    Press,         // 1000：按下與放開 / 1000: press and release
    ButtonMotion,  // 1002：再加上按著按鈕時的移動 / 1002: plus motion while a button is held
    AnyMotion,     // 1003：再加上任何移動 / 1003: plus any motion
};

/// 座標的編碼方式：預設（X10 位元組）、SGR（1006）或 urxvt（1015）。
/// How coordinates are encoded: the default X10 bytes, SGR (1006) or urxvt (1015).
enum class MouseEncoding : quint8 { Default, Sgr, Urxvt };

enum class MouseAction : quint8 { Press, Release, Motion };

// xterm 的按鈕編號；滾輪是 64 起的「按鈕」/ xterm's button numbers; the wheel is "buttons" from 64.
constexpr int kMouseLeft = 0;
constexpr int kMouseMiddle = 1;
constexpr int kMouseRight = 2;
constexpr int kMouseNoButton = 3;
constexpr int kMouseWheelUp = 64;
constexpr int kMouseWheelDown = 65;

/// 一次滑鼠事件；column 與 row 是畫面上從 0 起算的格子。
/// One mouse event; column and row are zero-based screen cells.
struct TerminalMouseEvent {
    MouseAction action = MouseAction::Press;
    int button = kMouseLeft;
    int column = 0;
    int row = 0;
    Qt::KeyboardModifiers modifiers;
};

/// Qt 的按鈕對應到 xterm 編號；其他按鈕（上一頁、下一頁鍵）回傳 -1。
/// A Qt button as an xterm number; other buttons (back, forward) give -1.
int mouseButtonCode(Qt::MouseButton button);
/// 移動時回報按著的按鈕中編號最小的一個，沒按時是 kMouseNoButton。
/// Motion reports the lowest-numbered held button, or kMouseNoButton when none is held.
int heldMouseButton(Qt::MouseButtons buttons);

/// 這個模式要不要回報這個事件 / Whether this tracking mode reports the event at all.
bool mouseTrackingReports(MouseTracking tracking, MouseAction action, int button);
/// 事件要送給程式的位元組；模式不回報或預設編碼的座標超過 223 時回傳空的。
/// The bytes the event sends to the program; empty when the mode does not report it, or when a
/// coordinate exceeds 223 in the default encoding (it cannot be expressed in one byte).
QByteArray encodeMouseEvent(const TerminalMouseEvent& event, MouseTracking tracking, MouseEncoding encoding);
/// 視窗焦點變化的回報（DECSET 1004）/ The focus change report (DECSET 1004).
QByteArray focusReportBytes(bool focused);

/// 程式要了滑鼠時點擊與滾輪交給它；按著 Shift 仍是本地選取（xterm 的慣例）。
/// With mouse reporting on, clicks and the wheel go to the program; Shift keeps local selection, as in xterm.
bool mouseGoesToProgram(MouseTracking tracking, Qt::KeyboardModifiers modifiers);
/// 替代畫面沒有滑鼠模式時，滾輪送方向鍵（xterm 的 alternateScroll）；lines 正數往上。
/// In the alternate screen without mouse mode, the wheel sends arrow keys (xterm's alternateScroll);
/// positive lines scroll up.
QByteArray alternateScrollBytes(int lines, bool applicationCursor);
/// 把滾輪角度累加起來換成格數，觸控板的小量捲動不會遺失；正數往上。
/// Accumulate wheel angle into whole notches so small touchpad deltas are not lost; positive is up.
int takeWheelSteps(int& accumulated, int angleDelta);

}  // namespace je
