#include "core/AnsiText.h"

#include <QtTest>

class TestAnsiText : public QObject {
    Q_OBJECT

private slots:
    void brokenWindowTitleCannotSwallowSubsequentOutputIndefinitely() {
        je::AnsiParser parser;
        parser.feed(QStringLiteral("\x1b]0;") + QString(8192, u'x'));
        const auto output = parser.feed(QStringLiteral("still here"));
        QCOMPARE(output.size(), 1);
        QCOMPARE(output.first().text, QStringLiteral("still here"));
    }

    void sgrColoursAndResetsSplitTheText() {
        je::AnsiParser parser;
        const QList<je::AnsiSpan> spans = parser.feed("ok \x1b[1;31mFAIL\x1b[0m done");
        QCOMPARE(spans.size(), 3);
        QCOMPARE(spans[0].text, QString("ok "));
        QCOMPARE(spans[1].text, QString("FAIL"));
        QCOMPARE(spans[1].style.foreground, 1);
        QVERIFY(spans[1].style.bold);
        QCOMPARE(spans[2].style, je::AnsiStyle());
    }

    void extendedColoursAreRead() {
        je::AnsiParser parser;
        QCOMPARE(parser.feed("\x1b[38;5;208mx")[0].style.foreground, 208);
        const int rgb = parser.feed("\x1b[38;2;1;2;3my")[0].style.foreground;
        QCOMPARE(rgb, je::AnsiStyle::kRgbFlag | 0x010203);
        QCOMPARE(parser.feed("\x1b[92mz")[0].style.foreground, 10);
    }

    void aSequenceSplitAcrossReadsWaits() {
        je::AnsiParser parser;
        QCOMPARE(parser.feed("a\x1b[3").size(), 1);
        const QList<je::AnsiSpan> spans = parser.feed("2mb");
        QCOMPARE(spans.size(), 1);
        QCOMPARE(spans[0].text, QString("b"));
        QCOMPARE(spans[0].style.foreground, 2);
    }

    void otherSequencesAreDropped() {
        je::AnsiParser parser;
        const QList<je::AnsiSpan> spans = parser.feed("\x1b]0;title\x07\x1b[2K\x1b[?25lclean");
        QCOMPARE(spans.size(), 1);
        QCOMPARE(spans[0].text, QString("clean"));
    }

    void thePaletteCoversCubeAndGreys() {
        QCOMPARE(je::AnsiParser::paletteRgb(16), 0u);
        QCOMPARE(je::AnsiParser::paletteRgb(231), 0xffffffu);
        QCOMPARE(je::AnsiParser::paletteRgb(232), 0x080808u);
    }
};

QTEST_GUILESS_MAIN(TestAnsiText)
#include "test_ansi_text.moc"
