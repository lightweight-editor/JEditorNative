#include "core/FuzzyMatch.h"

#include <QtTest>

class TestFuzzyMatch : public QObject {
    Q_OBJECT

private slots:
    void fileQueryUsesOneBasedCoordinatesAndNormalizesSeparators() {
        const auto query = je::parseFileQuery(R"(.\src\main.py:12:3)");
        QCOMPARE(query.pattern, QString("src/main.py"));
        QVERIFY(query.position.has_value());
        QCOMPARE(query.position->line, 11);
        QCOMPARE(query.position->character, 2);
        const auto line = je::parseFileQuery("main.py:1");
        QVERIFY(line.position.has_value());
        QCOMPARE(line.position->line, 0);
        QCOMPARE(line.position->character, 0);
        const auto drive = je::parseFileQuery(R"(D:\work\main.py:42)");
        QCOMPARE(drive.pattern, QString("D:/work/main.py"));
        QVERIFY(drive.position.has_value());
        QCOMPARE(drive.position->line, 41);
        const QStringList paths{"other/main.py", "src/main.py"};
        QCOMPARE(je::fuzzyRank(query.pattern, paths, 10), QList<int>{1});
    }

    void invalidLocationsRemainLiteral() {
        for (const QString& text : QStringList{"main.py", "a.py:0", "a.py:3:0", "a.py:9:", ":12",
                                               "main.py:4000000000", "a.py:1:2:3", "C:/lib/a.py"}) {
            const auto query = je::parseFileQuery(text);
            QVERIFY(!query.position.has_value());
            QCOMPARE(query.pattern, text);
        }
    }

    void aSubsequenceMatchesAndAnythingElseDoesNot() {
        QVERIFY(je::fuzzyScore(u"mw", u"MainWindow") >= 0);
        QCOMPARE(je::fuzzyScore(u"wm", u"MainWindow"), -1);
        QCOMPARE(je::fuzzyScore(u"xyz", u"MainWindow"), -1);
    }

    void caseIsIgnored() {
        QVERIFY(je::fuzzyScore(u"MAIN", u"main.py") >= 0);
    }

    void wordStartsScoreHigherThanLettersInTheMiddle() {
        QVERIFY(je::fuzzyScore(u"ce", u"CodeEditor") > je::fuzzyScore(u"ce", u"scenery"));
    }

    void aMatchInTheFileNameRanksAboveOneInTheFolders() {
        const QStringList candidates = {"editor/util/helpers.py", "src/editor.py", "editor/main.py"};
        const QList<int> ranked = je::fuzzyRank("editor", candidates, 10);
        QCOMPARE(ranked.first(), 1);
        QCOMPARE(ranked.size(), 3);
    }

    void anEmptyPatternKeepsTheOrderUpToTheLimit() {
        const QStringList candidates = {"b", "a", "c"};
        QCOMPARE(je::fuzzyRank("", candidates, 2), (QList<int>{0, 1}));
    }

    void theLimitIsRespected() {
        QStringList candidates;
        for (int i = 0; i < 50; ++i) {
            candidates.append(QStringLiteral("file%1.py").arg(i));
        }
        QCOMPARE(je::fuzzyRank("file", candidates, 7).size(), 7);
    }
};

QTEST_APPLESS_MAIN(TestFuzzyMatch)
#include "test_fuzzy_match.moc"
