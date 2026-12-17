#include "core/GitGraph.h"
#include "core/LocalHistory.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

namespace {

je::GitLogCommit commit(const QString& hash, const QStringList& parents) {
    je::GitLogCommit result;
    result.hash = hash;
    result.parents = parents;
    return result;
}

}  // namespace

class TestGitGraph : public QObject {
    Q_OBJECT

private slots:
    void logRecordsAreParsed() {
        QByteArray output("aaaa|aa|bbbb cccc|Ann|1700000000|HEAD -> main, origin/main, tag: v1|Merge x\x1e\n"
                          "bbbb|bb||Bob|1690000000||first\x1e\n");
        output.replace('|', '\0');
        const QList<je::GitLogCommit> commits = je::parseGitLogRecords(output);
        QCOMPARE(commits.size(), 2);
        QCOMPARE(commits[0].parents, (QStringList{"bbbb", "cccc"}));
        QCOMPARE(commits[0].refs, (QStringList{"main", "origin/main", "tag: v1"}));
        QCOMPARE(commits[0].time, 1700000000);
        QCOMPARE(commits[1].subject, QString("first"));
        QVERIFY(commits[1].parents.isEmpty());
    }

    void aLinearHistoryStaysInOneLane() {
        QStringList lanes;
        const QList<je::GraphRow> rows = je::layoutGraph({commit("c", {"b"}), commit("b", {"a"}), commit("a", {})}, lanes);
        for (const je::GraphRow& row : rows) {
            QCOMPARE(row.lane, 0);
            QCOMPARE(row.width, 1);
        }
        QVERIFY(rows[0].upper.isEmpty());
        QCOMPARE(rows[1].upper, (QList<je::GraphEdge>{{0, 0}}));
        QVERIFY(rows[2].lower.isEmpty());
        QVERIFY(lanes.isEmpty());
    }

    void aMergeOpensAndClosesASecondLane() {
        // m 合併 b 與 x；x 從 a 分出 / m merges b and x; x branched from a.
        QStringList lanes;
        const QList<je::GraphRow> rows =
            je::layoutGraph({commit("m", {"b", "x"}), commit("x", {"a"}), commit("b", {"a"}), commit("a", {})}, lanes);
        QCOMPARE(rows[0].lower, (QList<je::GraphEdge>{{0, 0}, {0, 1}}));
        QCOMPARE(rows[1].lane, 1);
        QCOMPARE(rows[2].lane, 0);
        // a 收回兩條線 / a collects both lanes.
        QCOMPARE(rows[3].lane, 0);
        QCOMPARE(rows[3].upper, (QList<je::GraphEdge>{{0, 0}, {1, 0}}));
        QCOMPARE(rows[3].width, 2);
    }

    void pagesContinueThroughTheLanes() {
        QStringList lanes;
        je::layoutGraph({commit("m", {"b", "x"})}, lanes);
        QCOMPARE(lanes, (QStringList{"b", "x"}));
        const QList<je::GraphRow> rows = je::layoutGraph({commit("x", {"a"})}, lanes);
        QCOMPARE(rows[0].lane, 1);
    }

    void localHistoryKeepsDistinctRevisionsWithLabels() {
        QTemporaryDir store;
        je::LocalHistory history(store.path());
        const QDateTime start = QDateTime::fromSecsSinceEpoch(1700000000, QTimeZone::UTC);
        QVERIFY(history.record("C:/p/a.py", "one", {}, start));
        QVERIFY(!history.record("C:/p/a.py", "one", {}, start.addSecs(1)));
        QVERIFY(history.record("C:/p/a.py", "two", {}, start.addSecs(2)));
        QVERIFY(history.record("C:/p/a.py", "two", QString::fromUtf8("發布前"), start.addSecs(3)));
        const QList<je::HistoryRevision> revisions = history.revisions("C:/p/a.py");
        QCOMPARE(revisions.size(), 3);
        QCOMPARE(revisions[0].label, QString::fromUtf8("發布前"));
        QCOMPARE(history.content(revisions[1]), QByteArray("two"));
        QCOMPARE(history.content(revisions[2]), QByteArray("one"));
        QVERIFY(history.revisions("C:/p/b.py").isEmpty());
    }

    void historyWorkersKeepRapidSnapshotsInOrderAfterTheOwnerIsGone() {
        QTemporaryDir store;
        const QString path = store.filePath("rapid.py");
        QFuture<QList<je::HistoryRevision>> listing;
        {
            je::LocalHistory history(store.path());
            history.recordAsync(path, "first\r\n");
            history.recordAsync(path, "second\n");
            history.recordAsync(path, "second\n");
            history.recordAsync(path, "third\n");
            listing = history.revisionsAsync(path);
        }
        QTRY_VERIFY(listing.isFinished());
        const auto revisions = listing.result();
        QCOMPARE(revisions.size(), 3);
        const je::LocalHistory history(store.path());
        QCOMPARE(history.content(revisions.first()), QByteArray("third\n"));
        QCOMPARE(history.content(revisions.last()), QByteArray("first\r\n"));
        const auto pair = history.textsAsync(revisions.last(), path, QString("unsaved\n"));
        QTRY_VERIFY(pair.isFinished());
        QVERIFY(pair.result().valid);
        QCOMPARE(pair.result().selected, QString("first\n"));
        QCOMPARE(pair.result().current, QString("unsaved\n"));
        QFile corrupt(revisions.first().storePath);
        QVERIFY(corrupt.open(QIODevice::WriteOnly));
        QVERIFY(corrupt.write("bad") == 3);
        corrupt.close();
        const auto invalid = history.textsAsync(revisions.first(), path, QString("unsaved\n"));
        QTRY_VERIFY(invalid.isFinished());
        QVERIFY(!invalid.result().valid);
    }

    void localHistoryPrunesByAgeAndSize() {
        QTemporaryDir store;
        je::LocalHistory history(store.path());
        const QDateTime now = QDateTime::fromSecsSinceEpoch(1700000000, QTimeZone::UTC);
        history.record("C:/p/old.py", "old", {}, now.addDays(-10));
        history.record("C:/p/new.py", QByteArray(1000, 'x'), {}, now.addSecs(-60));
        history.record("C:/p/new.py", QByteArray(1000, 'y'), {}, now.addSecs(-30));
        history.prune(je::LocalHistory::kDefaultDays, 1000000, now);
        QVERIFY(history.revisions("C:/p/old.py").isEmpty());
        QCOMPARE(history.revisions("C:/p/new.py").size(), 2);
        history.prune(je::LocalHistory::kDefaultDays, 30, now);
        QCOMPARE(history.revisions("C:/p/new.py").size(), 1);
        QCOMPARE(history.content(history.revisions("C:/p/new.py").first()), QByteArray(1000, 'y'));
    }
};

QTEST_GUILESS_MAIN(TestGitGraph)
#include "test_git_graph.moc"
