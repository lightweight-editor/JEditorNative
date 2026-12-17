#include "core/TextSearch.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

class TestTextSearch : public QObject {
    Q_OBJECT

private slots:
    void plainTextIsEscapedAndMatchedCaseInsensitively() {
        je::SearchOptions options;
        options.text = "a.b";
        const auto pattern = je::buildSearchPattern(options, nullptr);
        QVERIFY(pattern.has_value());
        const QList<je::SearchHit> hits = je::searchInText("A.B axb\nx a.b", *pattern, 100);
        QCOMPARE(hits.size(), 2);
        QCOMPARE(hits[1].line, 1);
        QCOMPARE(hits[1].column, 2);
        QCOMPARE(hits[1].lineText, QString("x a.b"));
    }

    void wholeWordsAndCaseAreHonoured() {
        je::SearchOptions options;
        options.text = "id";
        options.wholeWord = true;
        options.caseSensitive = true;
        const auto pattern = je::buildSearchPattern(options, nullptr);
        QCOMPARE(je::searchInText("id ID ident _id id", *pattern, 100).size(), 2);
    }

    void anInvalidRegexReportsWhy() {
        je::SearchOptions options;
        options.text = "(unclosed";
        options.regex = true;
        QString error;
        QVERIFY(!je::buildSearchPattern(options, &error).has_value());
        QVERIFY(!error.isEmpty());
    }

    void emptyMatchesAreSkippedAndTheLimitHolds() {
        je::SearchOptions options;
        options.text = "x*";
        options.regex = true;
        const auto pattern = je::buildSearchPattern(options, nullptr);
        QCOMPARE(je::searchInText("abc\nxx", *pattern, 100).size(), 1);
        options.text = "a";
        options.regex = false;
        QCOMPARE(je::searchInText(QString(500, u'a'), *je::buildSearchPattern(options, nullptr), 10).size(), 10);
    }

    void aProjectSearchSkipsBinaryFilesAndReportsRelativePaths() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile text(dir.filePath("notes.txt"));
        QVERIFY(text.open(QIODevice::WriteOnly));
        text.write("needle here\r\nnothing\r\nneedle again\r\n");
        text.close();
        QFile binary(dir.filePath("blob.bin"));
        QVERIFY(binary.open(QIODevice::WriteOnly));
        binary.write(QByteArray("needle\0\0", 8));
        binary.close();
        je::SearchOptions options;
        options.text = "needle";
        je::ProjectSearch search;
        QSignalSpy finished(&search, &je::ProjectSearch::finished);
        search.start(dir.path(), {"notes.txt", "blob.bin", "missing.txt"}, *je::buildSearchPattern(options, nullptr));
        QVERIFY(finished.wait(5000));
        const auto hits = finished.first().first().value<QList<je::SearchHit>>();
        QCOMPARE(hits.size(), 2);
        QCOMPARE(hits[0].path, QString("notes.txt"));
        QCOMPARE(hits[1].line, 2);
        QCOMPARE(hits[0].lineText, QString("needle here"));
    }
};

QTEST_GUILESS_MAIN(TestTextSearch)
#include "test_text_search.moc"
