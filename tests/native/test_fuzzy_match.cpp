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

    void matchedCharactersCanBeMarked() {
        QCOMPARE(je::fuzzyPositions(u"mw", u"MainWindow"), (QList<int>{0, 4}));
        // 連續的一段優先於零散的字元 / A run wins over scattered letters.
        QCOMPARE(je::fuzzyPositions(u"win", u"swift MainWindow"), (QList<int>{10, 11, 12}));
        QCOMPARE(je::fuzzyPositions(u" ord ", u"Order"), (QList<int>{0, 1, 2}));
        QVERIFY(je::fuzzyPositions(QStringView(), u"Order").isEmpty());
        QVERIFY(je::fuzzyPositions(u"zz", u"Order").isEmpty());
    }

    void caseIsIgnored() {
        QVERIFY(je::fuzzyScore(u"MAIN", u"main.py") >= 0);
    }

    void wordStartsScoreHigherThanLettersInTheMiddle() {
        QVERIFY(je::fuzzyScore(u"ce", u"CodeEditor") > je::fuzzyScore(u"ce", u"scenery"));
    }

    void aWholeWordBeatsScatteredLetters() {
        const QStringList candidates{"Run Markers in Gutter", "Remain", "Show Main Menu", "main"};
        QCOMPARE(je::fuzzyRank("main", candidates, 4), QList<int>({3, 2, 1, 0}));
        // 標示的也是字首那一處 / The highlighted letters are the ones at the word start.
        QCOMPARE(je::fuzzyPositions(u"main", u"remain main").first(), 7);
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

    void ranksOnlyEligibleRowsAndBreaksTiesByOriginalPosition() {
        const QStringList names{"A/long.py", "a.py", "a.py", "A.py", "a_b.py"};
        const auto key = [names](int i) -> std::optional<QString> {
            if (i == 1) {
                return std::nullopt;
            }
            return names[i];
        };
        QCOMPARE(je::fuzzyRank("a", 5, key, 2, nullptr), (QList<int>{2, 3}));
        QCOMPARE(je::fuzzyRank("", 5, key, 2, nullptr), (QList<int>{0, 2}));
        QCOMPARE(je::fuzzyRank("", names, -1), QList<int>());
    }

    void stopsReadingKeysAsSoonAsSuperseded() {
        std::atomic_bool cancel = false;
        int read = 0;
        const auto key = [&](int i) {
            ++read;
            cancel.store(i == 3);
            return QString::number(i);
        };
        QVERIFY(je::fuzzyRank("1", 200000, key, 300, &cancel).isEmpty());
        QCOMPARE(read, 4);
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
