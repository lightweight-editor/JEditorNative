#include "core/PtyProcess.h"
#include "core/TerminalKeys.h"
#include "core/VtScreen.h"

#include <QtTest>

namespace {

QString row(const je::VtScreen& screen, int index) {
    return screen.lineText(screen.historySize() + index);
}

}  // namespace

class TestVtScreen : public QObject {
    Q_OBJECT

private slots:
    void publishedScrollbackSurvivesFurtherOutputAndResize() {
        je::VtScreen screen(10, 2, 3);
        screen.feed(u"first\r\nsecond\r\nthird");
        const auto published = screen;
        QCOMPARE(published.historySize(), 1);
        screen.resize(5, 4);
        screen.feed(u"\r\nfour\r\nfive\r\nsix\r\nseven\r\neight");
        QCOMPARE(published.lineText(0), QString("first"));
        QCOMPARE(published.lineText(1), QString("second"));
        QCOMPARE(published.lineText(2), QString("third"));
        QVERIFY(screen.droppedLines() > 0);
    }

    void wideScrollbackHasAStorageLimitAndKeepsTheNewestLine() {
        constexpr int columns = 400;
        constexpr int rows = 4;
        constexpr int lines = 2000;
        constexpr std::size_t bytes = 8 * 1024 * 1024;
        je::VtScreen screen(columns, rows);
        const QString line = QString(columns - 2, u'q') + QStringLiteral("\r\n");
        for (int i = 0; i < lines; ++i) {
            screen.feed(line);
        }
        std::size_t cells = 0;
        for (int i = 0; i < screen.historySize(); ++i) {
            cells += screen.line(i).cells.size();
        }
        QVERIFY(cells * sizeof(je::TermCell) <= bytes);
        QCOMPARE(screen.historySize() + screen.droppedLines(), qint64{lines - rows + 1});
        screen.resize(columns, rows + 1);
        screen.feed(u"\x1b[3J");
        QCOMPARE(screen.historySize(), 0);
        screen.feed(u"last\r\n");
        QCOMPARE(screen.historySize(), 1);
    }

    void plainTextAndControlCharacters() {
        je::VtScreen screen(20, 4);
        screen.feed(u"hello\r\nworld\tx\bY");
        QCOMPARE(row(screen, 0), QString("hello"));
        QCOMPARE(row(screen, 1), QString("world   Y"));
        QCOMPARE(screen.cursorRow(), 1);
        QCOMPARE(screen.cursorColumn(), 9);
    }

    void longLinesWrapAndCopyWithoutABreak() {
        je::VtScreen screen(5, 3);
        screen.feed(u"abcdefgh");
        QCOMPARE(row(screen, 0), QString("abcde"));
        QCOMPARE(row(screen, 1), QString("fgh"));
        QVERIFY(screen.screenLine(0).wrapped);
        QCOMPARE(screen.text(screen.historySize(), 0, screen.historySize() + 1, 5), QString("abcdefgh"));
    }

    void theCursorStaysOnTheLastColumnUntilTheNextCharacter() {
        je::VtScreen screen(5, 3);
        screen.feed(u"abcde");
        QCOMPARE(screen.cursorRow(), 0);
        QCOMPARE(screen.cursorColumn(), 4);
        screen.feed(u"\r\n");
        QCOMPARE(screen.cursorRow(), 1);
        QCOMPARE(row(screen, 1), QString());
    }

    void scrollingFillsTheScrollbackUpToItsLimit() {
        je::VtScreen screen(10, 2, 3);
        screen.feed(u"1\r\n2\r\n3\r\n4\r\n5\r\n6");
        QCOMPARE(screen.historySize(), 3);
        QCOMPARE(screen.droppedLines(), 1);
        QCOMPARE(screen.lineText(0), QString("2"));
        QCOMPARE(row(screen, 0), QString("5"));
        QCOMPARE(row(screen, 1), QString("6"));
        // 回捲行去掉了尾端空白格 / Scrollback lines keep no trailing blank cells.
        QCOMPARE(screen.line(0).cells.size(), std::size_t{1});
    }

    void cursorMovementAndErasing() {
        je::VtScreen screen(10, 3);
        screen.feed(u"0123456789\x1b[2;3HXY\x1b[1;4H\x1b[K");
        QCOMPARE(row(screen, 0), QString("012"));
        QCOMPARE(row(screen, 1), QString("  XY"));
        screen.feed(u"\x1b[2J");
        QCOMPARE(row(screen, 1), QString());
        screen.feed(u"\x1b[3;5Habc\x1b[2D\x1b[P");
        QCOMPARE(row(screen, 2), QString("    ac"));
        screen.feed(u"\x1b[3;5H\x1b[2@");
        QCOMPARE(row(screen, 2), QString("      ac"));
    }

    void scrollRegionsKeepTheRestOfTheScreen() {
        je::VtScreen screen(5, 4);
        screen.feed(u"a\r\nb\r\nc\r\nd\x1b[2;3r\x1b[3;1H\n");
        QCOMPARE(row(screen, 0), QString("a"));
        QCOMPARE(row(screen, 1), QString("c"));
        QCOMPARE(row(screen, 2), QString());
        QCOMPARE(row(screen, 3), QString("d"));
        QCOMPARE(screen.historySize(), 0);
        screen.feed(u"\x1b[2;1H\x1bM");
        QCOMPARE(row(screen, 1), QString());
        QCOMPARE(row(screen, 2), QString("c"));
    }

    void graphicRenditionSetsColoursAndFlags() {
        je::VtScreen screen(20, 2);
        screen.feed(u"\x1b[1;31mR\x1b[38;5;200mI\x1b[48;2;1;2;3mT\x1b[0mN\x1b[7;94mB");
        const auto& cells = screen.screenLine(0).cells;
        QCOMPARE(cells[0].fg, je::TermColor::fromIndex(1));
        QVERIFY((cells[0].flags & je::kCellBold) != 0);
        QCOMPARE(cells[1].fg, je::TermColor::fromIndex(200));
        QCOMPARE(cells[2].bg, je::TermColor::fromRgb(1, 2, 3));
        QCOMPARE(cells[2].bg.kind(), je::TermColor::Kind::Rgb);
        QCOMPARE(cells[3].fg, je::TermColor{});
        QCOMPARE(cells[3].flags, quint8{0});
        QCOMPARE(cells[4].fg, je::TermColor::fromIndex(12));
        QVERIFY((cells[4].flags & je::kCellInverse) != 0);
    }

    void wideCharactersTakeTwoCells() {
        QCOMPARE(je::terminalCharWidth(U'中'), 2);
        QCOMPARE(je::terminalCharWidth(U'a'), 1);
        QCOMPARE(je::terminalCharWidth(0x0301), 0);
        QCOMPARE(je::terminalCharWidth(0x1F600), 2);
        je::VtScreen screen(5, 3);
        screen.feed(u"a中文");
        QCOMPARE(row(screen, 0), QString("a中文"));
        QVERIFY((screen.screenLine(0).cells[1].flags & je::kCellWide) != 0);
        QVERIFY((screen.screenLine(0).cells[2].flags & je::kCellWideTail) != 0);
        // 蓋掉寬字元的右半邊會清掉左半邊 / Overwriting the right half clears the left half.
        screen.feed(u"\x1b[1;3Hx");
        QCOMPARE(row(screen, 0), QString("a x文"));
        // 最後一格放不下寬字元：整個字換到下一行 / A wide character never splits across lines.
        je::VtScreen narrow(5, 3);
        narrow.feed(u"abcd字");
        QCOMPARE(row(narrow, 0), QString("abcd"));
        QCOMPARE(row(narrow, 1), QString("字"));
        QVERIFY(narrow.screenLine(0).wrapped);
    }

    void surrogatePairsSplitAcrossFeeds() {
        je::VtScreen screen(10, 2);
        const QString emoji = QString::fromUcs4(U"\U0001F600");
        screen.feed(QStringView(emoji).left(1));
        screen.feed(QStringView(emoji).mid(1));
        QCOMPARE(row(screen, 0), emoji);
        QCOMPARE(screen.cursorColumn(), 2);
    }

    void theAlternateScreenLeavesThePrimaryUntouched() {
        je::VtScreen screen(10, 3);
        screen.feed(u"shell$ \x1b[?1049h\x1b[Hvim");
        QVERIFY(screen.alternateScreen());
        QCOMPARE(row(screen, 0), QString("vim"));
        screen.feed(u"\x1b[?1049l");
        QVERIFY(!screen.alternateScreen());
        QCOMPARE(row(screen, 0), QString("shell$"));
        QCOMPARE(screen.cursorColumn(), 7);
    }

    void modesTitleAndReplies() {
        je::VtScreen screen(10, 3);
        screen.feed(u"\x1b[?25l\x1b[?2004h\x1b[?1004h\x1b[?1h\x1b]0;my title\x07\x1b[2;3H\x1b[6n");
        QVERIFY(!screen.cursorVisible());
        QVERIFY(screen.bracketedPaste());
        QVERIFY(screen.applicationCursorKeys());
        QVERIFY(screen.focusReporting());
        QCOMPARE(screen.title(), QString("my title"));
        QVERIFY(screen.takeTitleChanged());
        QVERIFY(!screen.takeTitleChanged());
        QCOMPARE(screen.takeReplies(), QString("\x1b[2;3R"));
        screen.feed(u"\x1b]2;other\x1b\\ok\x1bP1$r\x1b\\!");
        QCOMPARE(screen.title(), QString("other"));
        QCOMPARE(row(screen, 1), QString("  ok!"));
    }

    void unknownSequencesAreIgnored() {
        je::VtScreen screen(10, 2);
        screen.feed(u"a\x1b[?9001h\x1b[>4;1m\x1b(Bb\x1b[1 qc\x1b]133;A\x07" u"d");
        QCOMPARE(row(screen, 0), QString("abcd"));
    }

    void dirtyRegionsTrackChangedRows() {
        je::VtScreen screen(10, 4);
        screen.takeDirty();
        screen.feed(u"\x1b[3;1Hx");
        const je::DirtyRegion dirty = screen.takeDirty();
        QVERIFY(!dirty.full);
        QCOMPARE(dirty.first, 2);
        QCOMPARE(dirty.last, 2);
        QVERIFY(screen.takeDirty().isEmpty());
        screen.feed(u"\x1b[4;1H\n");
        QVERIFY(screen.takeDirty().full);
    }

    void resizingKeepsTheCursorLineAndPullsBackHistory() {
        je::VtScreen screen(10, 4);
        screen.feed(u"1\r\n2\r\n3\r\n4");
        screen.resize(6, 2);
        QCOMPARE(screen.rows(), 2);
        QCOMPARE(screen.columns(), 6);
        QCOMPARE(row(screen, 1), QString("4"));
        QCOMPARE(screen.cursorRow(), 1);
        QCOMPARE(screen.historySize(), 2);
        screen.resize(6, 4);
        QCOMPARE(row(screen, 0), QString("1"));
        QCOMPARE(row(screen, 3), QString("4"));
        QCOMPARE(screen.cursorRow(), 3);
        QCOMPARE(screen.screenLine(0).cells.size(), std::size_t{6});
    }

    void keysTranslateToXtermSequences() {
        const auto bytes = [](int key, Qt::KeyboardModifiers modifiers, const QString& text = {}, bool app = false) {
            return je::terminalKeyBytes(key, modifiers, text, app);
        };
        QCOMPARE(bytes(Qt::Key_Up, Qt::NoModifier), QByteArray("\x1b[A"));
        QCOMPARE(bytes(Qt::Key_Up, Qt::NoModifier, {}, true), QByteArray("\x1bOA"));
        QCOMPARE(bytes(Qt::Key_Right, Qt::ControlModifier), QByteArray("\x1b[1;5C"));
        QCOMPARE(bytes(Qt::Key_Delete, Qt::NoModifier), QByteArray("\x1b[3~"));
        QCOMPARE(bytes(Qt::Key_F5, Qt::ShiftModifier), QByteArray("\x1b[15;2~"));
        QCOMPARE(bytes(Qt::Key_F1, Qt::NoModifier), QByteArray("\x1bOP"));
        QCOMPARE(bytes(Qt::Key_Return, Qt::NoModifier, "\r"), QByteArray("\r"));
        QCOMPARE(bytes(Qt::Key_Backspace, Qt::NoModifier), QByteArray("\x7f"));
        QCOMPARE(bytes(Qt::Key_C, Qt::ControlModifier, "\x03"), QByteArray("\x03"));
        QCOMPARE(bytes(Qt::Key_BracketLeft, Qt::ControlModifier), QByteArray("\x1b"));
        QCOMPARE(bytes(Qt::Key_B, Qt::AltModifier, "b"), QByteArray("\x1b" "b"));
        QCOMPARE(bytes(Qt::Key_At, Qt::ControlModifier | Qt::AltModifier, "@"), QByteArray("@"));
        QCOMPARE(bytes(Qt::Key_unknown, Qt::NoModifier, QString::fromUtf8("中")), QByteArray("中"));
        QVERIFY(bytes(Qt::Key_Shift, Qt::ShiftModifier).isEmpty());
    }

    void pastedTextUsesEnterAndBracketedMarkers() {
        QCOMPARE(je::terminalPasteBytes("a\r\nb\nc", false), QByteArray("a\rb\rc"));
        QCOMPARE(je::terminalPasteBytes("x\x1b[201~y", true), QByteArray("\x1b[200~xy\x1b[201~"));
        // 拿掉一個標記後不能又拼出一個 / Removing one marker must not form another.
        QCOMPARE(je::terminalPasteBytes("\x1b[20\x1b[201~1~rm", true).count("\x1b[201~"), 1);
    }

    /// 名稱裡的字元不能變成殼層的指令 / No character of a name may turn into a command of the shell.
    void droppedFilesAreQuotedForTheShell() {
        const auto text = [](const char* path, const char* shell) { return je::droppedPathText(QString::fromUtf8(path), QString::fromUtf8(shell)); };
        QCOMPARE(text("C:/work/a_1.png", ""), QString("C:\\work\\a_1.png"));
        QCOMPARE(text("C:/圖片/a.png", "pwsh.exe"), QString::fromUtf8("C:\\圖片\\a.png"));
        QCOMPARE(text("C:/my work/it's.png", "C:\\Program Files\\PowerShell\\7\\pwsh.exe"), QString("\"C:\\my work\\it's.png\""));
        QCOMPARE(text("C:/a/$(calc)'s.txt", "pwsh.exe"), QString("'C:\\a\\$(calc)''s.txt'"));
        QCOMPARE(text("C:/a/\u201d;calc;\u2019.txt", "claude.cmd"), QString::fromUtf8("'C:\\a\\\u201d;calc;\u2019\u2019.txt'"));
        QCOMPARE(text("C:/a&b/$x.txt", "C:/Windows/System32/cmd.exe"), QString("\"C:\\a&b\\$x.txt\""));
        QCOMPARE(text("//server/share/a.txt", ""), QString("\\\\server\\share\\a.txt"));
        QCOMPARE(text("C:/my work/it's.png", "C:\\Program Files\\Git\\bin\\bash.exe"), QString("'C:/my work/it'\\''s.png'"));
        QCOMPARE(text("C:/my work/a.png", "C:\\Windows\\System32\\wsl.exe"), QString("'/mnt/c/my work/a.png'"));
        QCOMPARE(text("//wsl.localhost/Ubuntu/home/me/a.png", "wsl.exe"), QString("/home/me/a.png"));
        QCOMPARE(text("//wsl$/Ubuntu", "wsl"), QString("/"));
        QCOMPARE(text("/home/me/a.png", ""), QString("/home/me/a.png"));
        QCOMPARE(text("/home/me/$(id) `id`.png", "/bin/zsh"), QString("'/home/me/$(id) `id`.png'"));
        QVERIFY(text("/home/me/a\nrm -rf x", "/bin/bash").isEmpty());
        QVERIFY(text("", "").isEmpty());
    }

    void commandLinesAreQuotedForWindows() {
        QCOMPARE(je::windowsCommandLine({"pwsh.exe", "-NoLogo"}), QString("pwsh.exe -NoLogo"));
        QCOMPARE(je::windowsCommandLine({"C:/Program Files/x.exe", ""}), QString("\"C:/Program Files/x.exe\" \"\""));
        QCOMPARE(je::windowsCommandLine({"say \"hi\""}), QString("\"say \\\"hi\\\"\""));
        QCOMPARE(je::windowsCommandLine({"C:\\dir with space\\"}), QString("\"C:\\dir with space\\\\\""));
    }
};

QTEST_APPLESS_MAIN(TestVtScreen)
#include "test_vt_screen.moc"
