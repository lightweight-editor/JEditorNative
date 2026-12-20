#include "core/TerminalReflow.h"
#include "core/VtScreen.h"

#include <QtTest>

namespace {

QString row(const je::VtScreen& screen, int index) {
    return screen.lineText(screen.historySize() + index);
}

// 全部的文字（回捲加畫面），自動換行的行接在一起 / All text (scrollback and screen), wrapped lines joined.
/// 整個畫面的文字；畫面底下沒用到的空白列會多出換行，所以去掉結尾的換行
/// The whole screen's text; unused blank rows at the bottom add line breaks, so trailing ones are dropped.
QString allText(const je::VtScreen& screen) {
    QString text = screen.text(0, 0, screen.lineCount() - 1, screen.columns());
    while (text.endsWith(u'\n')) {
        text.chop(1);
    }
    return text;
}

const je::TermCell& cursorCell(const je::VtScreen& screen) {
    return screen.screenLine(screen.cursorRow()).cells[static_cast<std::size_t>(screen.cursorColumn())];
}

bool splitsAWideCharacter(const je::VtScreen& screen) {
    for (int index = 0; index < screen.lineCount(); ++index) {
        const auto& cells = screen.line(index).cells;
        for (std::size_t column = 0; column < cells.size(); ++column) {
            const bool tail = (cells[column].flags & je::kCellWideTail) != 0;
            const bool afterHead = column > 0 && (cells[column - 1].flags & je::kCellWide) != 0;
            const bool head = (cells[column].flags & je::kCellWide) != 0;
            if (tail != afterHead || (head && column + 1 == cells.size())) {
                return true;
            }
        }
    }
    return false;
}

}  // namespace

class TestTerminalReflow : public QObject {
    Q_OBJECT

private slots:
    void onlyAutoWrapMarksALineWrapped() {
        je::VtScreen screen(5, 4);
        screen.feed(u"abcdefg");
        QVERIFY(screen.screenLine(0).wrapped);
        QVERIFY(!screen.screenLine(1).wrapped);
        // 剛好填滿再換行：游標等著換行時的 CR LF 不算自動換行
        // Exactly full then a line break: CR LF while the wrap is pending is not an automatic wrap.
        je::VtScreen exact(5, 4);
        exact.feed(u"abcde\r\nxy\x1b[3;1Hlong text");
        QVERIFY(!exact.screenLine(0).wrapped);
        QVERIFY(exact.screenLine(2).wrapped);
        exact.feed(u"\x1b[3;1H\x1b[K");
        QVERIFY(!exact.screenLine(2).wrapped);
    }

    void narrowingRewrapsAndKeepsTheCursorAfterTheText() {
        je::VtScreen screen(10, 4);
        screen.feed(u"0123456789abc");
        screen.resize(4, 4);
        QCOMPARE(row(screen, 0), QString("0123"));
        QCOMPARE(row(screen, 1), QString("4567"));
        QCOMPARE(row(screen, 2), QString("89ab"));
        QCOMPARE(row(screen, 3), QString("c"));
        QVERIFY(screen.screenLine(2).wrapped);
        QVERIFY(!screen.screenLine(3).wrapped);
        QCOMPARE(screen.cursorRow(), 3);
        QCOMPARE(screen.cursorColumn(), 1);
        QCOMPARE(allText(screen), QString("0123456789abc"));
    }

    void wideningJoinsTheWrappedLines() {
        je::VtScreen screen(4, 4);
        screen.feed(u"0123456789abc\r\nnext");
        QCOMPARE(row(screen, 3), QString("next"));
        screen.resize(20, 4);
        QCOMPARE(row(screen, 0), QString("0123456789abc"));
        QVERIFY(!screen.screenLine(0).wrapped);
        QCOMPARE(row(screen, 1), QString("next"));
        QCOMPARE(screen.cursorRow(), 1);
        QCOMPARE(screen.cursorColumn(), 4);
        QCOMPARE(screen.historySize(), 0);
    }

    void theCursorStaysOnItsCharacter() {
        je::VtScreen screen(10, 5);
        screen.feed(u"0123456789abcdef\x1b[2;2H");
        QVERIFY(cursorCell(screen).ch == U'b');
        screen.resize(4, 5);
        QVERIFY(cursorCell(screen).ch == U'b');
        QCOMPARE(screen.cursorRow(), 2);
        QCOMPARE(screen.cursorColumn(), 3);
        screen.resize(7, 5);
        QVERIFY(cursorCell(screen).ch == U'b');
        QCOMPARE(screen.cursorRow(), 1);
        QCOMPARE(screen.cursorColumn(), 4);
    }

    void aPendingWrapSurvivesTheReflow() {
        je::VtScreen screen(10, 3);
        screen.feed(u"abcdefgh");
        screen.resize(4, 3);
        // 游標在第二行行尾等著換行，下一個字落在第三行開頭
        // The cursor waits at the end of the second row; the next character starts the third.
        QCOMPARE(screen.cursorRow(), 1);
        QCOMPARE(screen.cursorColumn(), 3);
        screen.feed(u"X");
        QCOMPARE(row(screen, 1), QString("efgh"));
        QCOMPARE(row(screen, 2), QString("X"));
        QCOMPARE(allText(screen), QString("abcdefghX"));
    }

    void wideCharactersStayWholeAtTheBoundary() {
        je::VtScreen screen(5, 3);
        screen.feed(u"ab中文字");
        QCOMPARE(row(screen, 0), QString("ab中"));
        QCOMPARE(row(screen, 1), QString("文字"));
        // 換行留下的那格不算進複製的文字 / The cell left by the wrap is not part of copied text.
        QCOMPARE(allText(screen), QString("ab中文字"));
        screen.resize(4, 3);
        QCOMPARE(row(screen, 0), QString("ab中"));
        QCOMPARE(row(screen, 1), QString("文字"));
        QCOMPARE(screen.cursorRow(), 1);
        QCOMPARE(screen.cursorColumn(), 3);
        QVERIFY(!splitsAWideCharacter(screen));
        screen.resize(3, 3);
        QCOMPARE(screen.historySize(), 1);
        QCOMPARE(screen.lineText(0), QString("ab"));
        QCOMPARE(row(screen, 0), QString("中"));
        QCOMPARE(row(screen, 1), QString("文"));
        QCOMPARE(row(screen, 2), QString("字"));
        QCOMPARE(screen.cursorColumn(), 2);
        QCOMPARE(allText(screen), QString("ab中文字"));
        QVERIFY(!splitsAWideCharacter(screen));
        screen.resize(10, 3);
        QCOMPARE(row(screen, 0), QString("ab中文字"));
        QCOMPARE(screen.cursorRow(), 0);
        QCOMPARE(screen.cursorColumn(), 8);
        QVERIFY(!splitsAWideCharacter(screen));
    }

    void scrollbackIsReflowedWithTheScreen() {
        je::VtScreen screen(10, 2, 100);
        screen.feed(u"aaaaaaaaaaBBB\r\nline2\r\nline3");
        QCOMPARE(screen.historySize(), 2);
        screen.resize(20, 2);
        QCOMPARE(screen.historySize(), 1);
        QCOMPARE(screen.lineText(0), QString("aaaaaaaaaaBBB"));
        QCOMPARE(row(screen, 0), QString("line2"));
        QCOMPARE(row(screen, 1), QString("line3"));
        screen.resize(5, 2);
        QCOMPARE(screen.historySize(), 3);
        QCOMPARE(screen.lineText(0), QString("aaaaa"));
        QCOMPARE(screen.lineText(2), QString("BBB"));
        QCOMPARE(row(screen, 1), QString("line3"));
        QCOMPARE(allText(screen), QString("aaaaaaaaaaBBB\nline2\nline3"));
    }

    void unchangedScrollbackLinesAreShared() {
        je::VtScreen screen(10, 2, 100);
        screen.feed(u"short\r\n0123456789xyz\r\nlast");
        const je::VtScreen before = screen;
        screen.resize(30, 2);
        QCOMPARE(screen.lineText(0), QString("short"));
        // 放得下又沒接續的行直接共用，不必複製 / A line that fits and continues nowhere is shared, not copied.
        QVERIFY(&screen.line(0) == &before.line(0));
        // 先前發布的快照不受影響 / A snapshot published earlier is untouched.
        QCOMPARE(before.lineText(1), QString("0123456789"));
    }

    void theAlternateScreenIsNotReflowed() {
        je::VtScreen screen(10, 3);
        screen.feed(u"0123456789abc\x1b[?1049h\x1b[Hvim-screen");
        const quint64 generation = screen.layoutGeneration();
        screen.resize(5, 3);
        QVERIFY(screen.layoutGeneration() != generation);
        QCOMPARE(row(screen, 0), QString("vim-s"));
        QCOMPARE(row(screen, 1), QString());
        screen.feed(u"\x1b[?1049l");
        QCOMPARE(row(screen, 0), QString("01234"));
        QCOMPARE(row(screen, 2), QString("abc"));
        QCOMPARE(screen.cursorRow(), 2);
        QCOMPARE(screen.cursorColumn(), 3);
    }

    void onlyAWidthChangeReflows() {
        je::VtScreen screen(10, 3);
        screen.feed(u"0123456789abc");
        const quint64 generation = screen.layoutGeneration();
        screen.resize(10, 5);
        QCOMPARE(screen.layoutGeneration(), generation);
        QVERIFY(screen.screenLine(0).wrapped);
        screen.resize(8, 5);
        QVERIFY(screen.layoutGeneration() != generation);
    }

    void largeScrollbackKeepsEveryLine() {
        constexpr int kLines = 3000;
        constexpr int kLength = 100;
        je::VtScreen screen(80, 24, 10000);
        const QString line = QString(kLength, u'x') + QStringLiteral("\r\n");
        for (int index = 0; index < kLines; ++index) {
            screen.feed(line);
        }
        screen.resize(120, 24);
        // 每個邏輯行都接回一行；最後一行是游標所在的空行
        // Every logical line joins back into one; the last is the empty cursor line.
        QCOMPARE(screen.historySize() + screen.cursorRow(), kLines);
        QCOMPARE(screen.lineText(0), QString(kLength, u'x'));
        screen.resize(50, 24);
        QCOMPARE(screen.historySize() + screen.cursorRow(), kLines * 2);
        QVERIFY(screen.line(0).wrapped);
    }

    void reflowHandlesSharedLinesDirectly() {
        auto line = std::make_shared<je::TermLine>();
        for (const char32_t ch : U"abcdef") {
            if (ch != 0) {
                je::TermCell cell;
                cell.ch = ch;
                line->cells.push_back(cell);
            }
        }
        je::ReflowCursor cursor{0, 2, false};
        const auto lines = je::reflowTerminalLines({line}, 4, cursor);
        QCOMPARE(lines.size(), std::size_t{2});
        QVERIFY(lines[0]->wrapped);
        QCOMPARE(lines[1]->cells.size(), std::size_t{2});
        QCOMPARE(cursor.line, 0);
        QCOMPARE(cursor.column, 2);
    }
};

QTEST_APPLESS_MAIN(TestTerminalReflow)
#include "test_terminal_reflow.moc"
