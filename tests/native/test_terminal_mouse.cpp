#include "core/TerminalMouse.h"
#include "core/VtScreen.h"

#include <QtTest>

namespace {

using je::MouseAction;
using je::MouseEncoding;
using je::MouseTracking;

// 預設編碼：ESC [ M 後接三個位元組，各加 32；column 與 row 從 1 起算
// The default encoding: ESC [ M and three bytes, each plus 32; column and row are one-based.
QByteArray legacy(int code, int column, int row) {
    constexpr int kOffset = 32;
    QByteArray bytes("\x1b[M");
    bytes += static_cast<char>(code + kOffset);
    bytes += static_cast<char>(column + kOffset);
    bytes += static_cast<char>(row + kOffset);
    return bytes;
}

QByteArray encode(MouseAction action, int button, int column, int row, MouseTracking tracking,
                  MouseEncoding encoding, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    return je::encodeMouseEvent({action, button, column, row, modifiers}, tracking, encoding);
}

}  // namespace

class TestTerminalMouse : public QObject {
    Q_OBJECT

private slots:
    void defaultEncodingSendsBytes() {
        const auto mode = MouseTracking::ButtonMotion;
        QCOMPARE(encode(MouseAction::Press, je::kMouseLeft, 0, 0, mode, MouseEncoding::Default), legacy(0, 1, 1));
        QCOMPARE(encode(MouseAction::Press, je::kMouseRight, 4, 2, mode, MouseEncoding::Default), legacy(2, 5, 3));
        // 舊編碼的放開一律是按鈕 3 / A legacy release is always button 3.
        QCOMPARE(encode(MouseAction::Release, je::kMouseRight, 4, 2, mode, MouseEncoding::Default), legacy(3, 5, 3));
        // 拖曳加 32 / Dragging adds 32.
        QCOMPARE(encode(MouseAction::Motion, je::kMouseLeft, 1, 1, mode, MouseEncoding::Default), legacy(32, 2, 2));
        QCOMPARE(encode(MouseAction::Press, je::kMouseWheelUp, 0, 0, mode, MouseEncoding::Default), legacy(64, 1, 1));
        QCOMPARE(encode(MouseAction::Press, je::kMouseWheelDown, 0, 0, mode, MouseEncoding::Default), legacy(65, 1, 1));
    }

    void legacyCoordinatesStopAt223() {
        const auto mode = MouseTracking::Press;
        QCOMPARE(encode(MouseAction::Press, je::kMouseLeft, 222, 222, mode, MouseEncoding::Default),
                 legacy(0, 223, 223));
        QVERIFY(encode(MouseAction::Press, je::kMouseLeft, 223, 0, mode, MouseEncoding::Default).isEmpty());
        QVERIFY(encode(MouseAction::Press, je::kMouseLeft, 0, 223, mode, MouseEncoding::Default).isEmpty());
        // SGR 與 urxvt 用十進位，沒有這個上限 / SGR and urxvt are decimal and have no such limit.
        QCOMPARE(encode(MouseAction::Press, je::kMouseLeft, 499, 300, mode, MouseEncoding::Sgr),
                 QByteArray("\x1b[<0;500;301M"));
        QCOMPARE(encode(MouseAction::Press, je::kMouseLeft, 499, 300, mode, MouseEncoding::Urxvt),
                 QByteArray("\x1b[32;500;301M"));
    }

    void sgrEncodingKeepsTheReleasedButton() {
        const auto mode = MouseTracking::AnyMotion;
        QCOMPARE(encode(MouseAction::Press, je::kMouseLeft, 4, 9, mode, MouseEncoding::Sgr),
                 QByteArray("\x1b[<0;5;10M"));
        QCOMPARE(encode(MouseAction::Release, je::kMouseLeft, 4, 9, mode, MouseEncoding::Sgr),
                 QByteArray("\x1b[<0;5;10m"));
        QCOMPARE(encode(MouseAction::Release, je::kMouseMiddle, 0, 0, mode, MouseEncoding::Sgr),
                 QByteArray("\x1b[<1;1;1m"));
        QCOMPARE(encode(MouseAction::Motion, je::kMouseNoButton, 2, 3, mode, MouseEncoding::Sgr),
                 QByteArray("\x1b[<35;3;4M"));
        QCOMPARE(encode(MouseAction::Motion, je::kMouseRight, 2, 3, mode, MouseEncoding::Sgr),
                 QByteArray("\x1b[<34;3;4M"));
        QCOMPARE(encode(MouseAction::Press, je::kMouseWheelDown, 0, 1, mode, MouseEncoding::Sgr),
                 QByteArray("\x1b[<65;1;2M"));
    }

    void urxvtEncodingIsDecimalWithOffset() {
        const auto mode = MouseTracking::Press;
        QCOMPARE(encode(MouseAction::Press, je::kMouseLeft, 0, 0, mode, MouseEncoding::Urxvt),
                 QByteArray("\x1b[32;1;1M"));
        QCOMPARE(encode(MouseAction::Release, je::kMouseLeft, 0, 0, mode, MouseEncoding::Urxvt),
                 QByteArray("\x1b[35;1;1M"));
        QCOMPARE(encode(MouseAction::Press, je::kMouseWheelUp, 9, 4, mode, MouseEncoding::Urxvt),
                 QByteArray("\x1b[96;10;5M"));
    }

    void modifiersAddTheirBits() {
        const auto mode = MouseTracking::Press;
        const auto sgr = [](Qt::KeyboardModifiers modifiers) {
            return encode(MouseAction::Press, je::kMouseLeft, 0, 0, MouseTracking::Press, MouseEncoding::Sgr,
                          modifiers);
        };
        QCOMPARE(sgr(Qt::ShiftModifier), QByteArray("\x1b[<4;1;1M"));
        QCOMPARE(sgr(Qt::AltModifier), QByteArray("\x1b[<8;1;1M"));
        QCOMPARE(sgr(Qt::MetaModifier), QByteArray("\x1b[<8;1;1M"));
        QCOMPARE(sgr(Qt::ControlModifier), QByteArray("\x1b[<16;1;1M"));
        QCOMPARE(sgr(Qt::ShiftModifier | Qt::AltModifier | Qt::ControlModifier), QByteArray("\x1b[<28;1;1M"));
        QCOMPARE(encode(MouseAction::Press, je::kMouseWheelUp, 0, 0, mode, MouseEncoding::Sgr, Qt::ControlModifier),
                 QByteArray("\x1b[<80;1;1M"));
        // X10 模式不帶修飾鍵 / X10 mode carries no modifiers.
        QCOMPARE(encode(MouseAction::Press, je::kMouseLeft, 0, 0, MouseTracking::X10, MouseEncoding::Default,
                        Qt::ControlModifier),
                 legacy(0, 1, 1));
    }

    void eachModeReportsItsEvents() {
        QVERIFY(!je::mouseTrackingReports(MouseTracking::Off, MouseAction::Press, je::kMouseLeft));
        QVERIFY(je::mouseTrackingReports(MouseTracking::X10, MouseAction::Press, je::kMouseLeft));
        QVERIFY(!je::mouseTrackingReports(MouseTracking::X10, MouseAction::Release, je::kMouseLeft));
        QVERIFY(je::mouseTrackingReports(MouseTracking::Press, MouseAction::Release, je::kMouseLeft));
        QVERIFY(!je::mouseTrackingReports(MouseTracking::Press, MouseAction::Motion, je::kMouseLeft));
        QVERIFY(je::mouseTrackingReports(MouseTracking::ButtonMotion, MouseAction::Motion, je::kMouseLeft));
        QVERIFY(!je::mouseTrackingReports(MouseTracking::ButtonMotion, MouseAction::Motion, je::kMouseNoButton));
        QVERIFY(je::mouseTrackingReports(MouseTracking::AnyMotion, MouseAction::Motion, je::kMouseNoButton));
        // 滾輪沒有放開 / The wheel is never released.
        QVERIFY(!je::mouseTrackingReports(MouseTracking::AnyMotion, MouseAction::Release, je::kMouseWheelUp));
        QVERIFY(encode(MouseAction::Motion, je::kMouseLeft, 0, 0, MouseTracking::Press, MouseEncoding::Sgr).isEmpty());
        QVERIFY(encode(MouseAction::Press, je::kMouseLeft, 0, 0, MouseTracking::Off, MouseEncoding::Sgr).isEmpty());
    }

    void qtButtonsMapToXtermNumbers() {
        QCOMPARE(je::mouseButtonCode(Qt::LeftButton), je::kMouseLeft);
        QCOMPARE(je::mouseButtonCode(Qt::MiddleButton), je::kMouseMiddle);
        QCOMPARE(je::mouseButtonCode(Qt::RightButton), je::kMouseRight);
        QCOMPARE(je::mouseButtonCode(Qt::BackButton), -1);
        QCOMPARE(je::heldMouseButton(Qt::RightButton | Qt::MiddleButton), je::kMouseMiddle);
        QCOMPARE(je::heldMouseButton(Qt::NoButton), je::kMouseNoButton);
    }

    void focusEventsAndShiftOverride() {
        QCOMPARE(je::focusReportBytes(true), QByteArray("\x1b[I"));
        QCOMPARE(je::focusReportBytes(false), QByteArray("\x1b[O"));
        QVERIFY(!je::mouseGoesToProgram(MouseTracking::Off, Qt::NoModifier));
        QVERIFY(je::mouseGoesToProgram(MouseTracking::Press, Qt::NoModifier));
        QVERIFY(je::mouseGoesToProgram(MouseTracking::AnyMotion, Qt::ControlModifier));
        // Shift 留給本地選取 / Shift keeps local selection.
        QVERIFY(!je::mouseGoesToProgram(MouseTracking::Press, Qt::ShiftModifier));
        QVERIFY(!je::mouseGoesToProgram(MouseTracking::X10, Qt::ShiftModifier | Qt::ControlModifier));
    }

    void wheelStepsAndAlternateScroll() {
        int accumulated = 0;
        QCOMPARE(je::takeWheelSteps(accumulated, 120), 1);
        QCOMPARE(je::takeWheelSteps(accumulated, 60), 0);
        QCOMPARE(je::takeWheelSteps(accumulated, 60), 1);
        QCOMPARE(je::takeWheelSteps(accumulated, -240), -2);
        // 換方向時丟掉零頭 / A change of direction drops the remainder.
        QCOMPARE(je::takeWheelSteps(accumulated, 60), 0);
        QCOMPARE(je::takeWheelSteps(accumulated, -120), -1);
        QCOMPARE(je::alternateScrollBytes(3, false), QByteArray("\x1b[A\x1b[A\x1b[A"));
        QCOMPARE(je::alternateScrollBytes(-2, true), QByteArray("\x1bOB\x1bOB"));
        QVERIFY(je::alternateScrollBytes(0, false).isEmpty());
    }

    void screenTracksTheRequestedModes() {
        je::VtScreen screen(10, 3);
        QVERIFY(screen.mouseTracking() == MouseTracking::Off);
        QVERIFY(screen.alternateScroll());
        screen.feed(u"\x1b[?1000h\x1b[?1006h");
        QVERIFY(screen.mouseTracking() == MouseTracking::Press);
        QVERIFY(screen.mouseEncoding() == MouseEncoding::Sgr);
        screen.feed(u"\x1b[?1002h");
        QVERIFY(screen.mouseTracking() == MouseTracking::ButtonMotion);
        // 1005 不支援，編碼不變 / 1005 is unsupported and leaves the encoding alone.
        screen.feed(u"\x1b[?1005h");
        QVERIFY(screen.mouseEncoding() == MouseEncoding::Sgr);
        // 關掉任何一個滑鼠模式就全關 / Resetting any mouse mode turns reporting off.
        screen.feed(u"\x1b[?1000l");
        QVERIFY(screen.mouseTracking() == MouseTracking::Off);
        screen.feed(u"\x1b[?9h");
        QVERIFY(screen.mouseTracking() == MouseTracking::X10);
        screen.feed(u"\x1b[?1003;1015;1004h\x1b[?1007l");
        QVERIFY(screen.mouseTracking() == MouseTracking::AnyMotion);
        QVERIFY(screen.mouseEncoding() == MouseEncoding::Urxvt);
        QVERIFY(screen.focusReporting());
        QVERIFY(!screen.alternateScroll());
        screen.feed(u"\x1b" u"c");
        QVERIFY(screen.mouseTracking() == MouseTracking::Off);
        QVERIFY(screen.mouseEncoding() == MouseEncoding::Default);
        QVERIFY(!screen.focusReporting());
        QVERIFY(screen.alternateScroll());
    }

    void softResetClearsModesButKeepsText() {
        je::VtScreen screen(10, 3);
        screen.feed(u"kept\x1b[?1003h\x1b[?1006h\x1b[?1004h\x1b[?1h\x1b[!p");
        QVERIFY(screen.mouseTracking() == MouseTracking::Off);
        QVERIFY(screen.mouseEncoding() == MouseEncoding::Default);
        QVERIFY(!screen.focusReporting());
        QVERIFY(!screen.applicationCursorKeys());
        QCOMPARE(screen.lineText(0), QString("kept"));
    }
};

QTEST_APPLESS_MAIN(TestTerminalMouse)
#include "test_terminal_mouse.moc"
