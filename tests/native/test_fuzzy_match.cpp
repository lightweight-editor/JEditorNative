#include "core/FuzzyMatch.h"

#include <QtTest>

class TestFuzzyMatch : public QObject {
    Q_OBJECT

private slots:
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
