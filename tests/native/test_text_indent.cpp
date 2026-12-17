#include "core/TextIndent.h"

#include <QtTest>

class TestTextIndent : public QObject {
    Q_OBJECT

private slots:
    void wholeLinesMoveToTheCaret() {
        const QString pasted = "    if x:\n        y()\n    z()";
        QCOMPARE(je::reindentPastedText(pasted, "        ", 4), QString("if x:\n            y()\n        z()"));
    }

    void aBlockCopiedFromMidLineKeepsItsShape() {
        // 從 "def" 開始選取，第一行沒有縮排：基準縮排從其餘各行推算
        // Selected from "def": the first line has no indentation, so the base comes from the others.
        const QString pasted = "def f():\n        return 1";
        QCOMPARE(je::reindentPastedText(pasted, "", 4), QString("def f():\n    return 1"));
    }

    void blankLinesStayEmptyAndATrailingBreakRestoresTheIndent() {
        const QString pasted = "a = 1\n\n  \nb = 2\n";
        QCOMPARE(je::reindentPastedText(pasted, "    ", 4), QString("a = 1\n\n\n    b = 2\n    "));
    }

    void aSingleLineIsLeftAlone() {
        QCOMPARE(je::reindentPastedText("  x = 1", "        ", 4), QString("  x = 1"));
        QCOMPARE(je::leadingWhitespace("\t  x"), QString("\t  "));
    }
};

QTEST_GUILESS_MAIN(TestTextIndent)
#include "test_text_indent.moc"
