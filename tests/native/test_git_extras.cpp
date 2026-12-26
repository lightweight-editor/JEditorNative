#include "core/BreakpointStore.h"
#include "core/GitParse.h"
#include "core/SpaceChanges.h"
#include "ui/GitIntegration.h"

#include <QtTest>

class TestGitExtras : public QObject {
    Q_OBJECT

private slots:
    void hunksKeepBothRangesAndRevertOneChange() {
        const QStringList base = {"a", "b", "c", "d", "e"};
        const QStringList current = {"a", "B", "c", "d", "x", "y", "e"};
        const QList<je::DiffHunk> hunks = je::diffHunks(base, current, 100);
        QCOMPARE(hunks, (QList<je::DiffHunk>{{1, 1, 1, 1}, {4, 0, 4, 2}}));
        QCOMPARE(je::hunkAtLine(hunks, 5)->currentStart, 4);
        QVERIFY(!je::hunkAtLine(hunks, 2).has_value());
        QCOMPARE(je::revertHunk(base, current, hunks[1]), (QStringList{"a", "B", "c", "d", "e"}));
        QCOMPARE(je::diffLines(base, current, 100).size(), 2);
    }

    void aDeletionIsFoundOnTheLineItMarks() {
        const QStringList base = {"a", "b", "c"};
        const QStringList current = {"a", "c"};
        const QList<je::DiffHunk> hunks = je::diffHunks(base, current, 100);
        QCOMPARE(hunks, (QList<je::DiffHunk>{{1, 1, 1, 0}}));
        QCOMPARE(je::revertHunk(base, current, *je::hunkAtLine(hunks, 1)), base);
    }

    void sideBySideRowsLineUp() {
        const QStringList base = {"a", "b", "c"};
        const QStringList current = {"a", "B", "B2", "c", "d"};
        const QList<je::SideBySideRow> rows = je::alignTexts({base, current, je::diffHunks(base, current, 100)}, std::nullopt).rows;
        QCOMPARE(rows.size(), 5);
        QCOMPARE(rows[1].kind, je::SideBySideRow::Kind::Changed);
        QCOMPARE(rows[2].kind, je::SideBySideRow::Kind::Added);
        QCOMPARE(rows[2].leftLine, -1);
        QCOMPARE(rows[3].left, QString("c"));
        QCOMPARE(rows[3].right, QString("c"));
        QCOMPARE(rows[4].kind, je::SideBySideRow::Kind::Added);
    }

    void blamePorcelainRepeatsCommitInfo() {
        const QByteArray output =
            "1111111111111111111111111111111111111111 1 1 2\nauthor Ann\nauthor-time 1700000000\nsummary First\n"
            "filename a.py\n\tline one\n1111111111111111111111111111111111111111 2 2\n\tline two\n"
            "0000000000000000000000000000000000000000 3 3 1\nauthor Not Committed Yet\nsummary Version of a.py\n"
            "filename a.py\n\tline three\n";
        const QList<je::BlameLine> lines = je::parseBlamePorcelain(output);
        QCOMPARE(lines.size(), 3);
        QCOMPARE(lines[1].author, QString("Ann"));
        QCOMPARE(lines[1].summary, QString("First"));
        QCOMPARE(lines[0].authorTime, 1700000000);
        QVERIFY(lines[2].uncommitted());
        QVERIFY(!lines[0].uncommitted());
    }

    void blameRecognizesSha256Repositories() {
        const QByteArray commit(64, 'a');
        const QByteArray output = commit + " 1 1 1\nauthor Ann\n\tfirst\n"
                                  + QByteArray(64, '0') + " 2 2 1\nauthor Not Committed Yet\n\tsecond\n";
        const auto lines = je::parseBlamePorcelain(output);
        QCOMPARE(lines.size(), 2);
        QCOMPARE(lines[0].commit, QString::fromLatin1(commit));
        QCOMPARE(lines[0].author, QString("Ann"));
        QVERIFY(lines[1].uncommitted());
    }

    void logAndStashListsAreParsed() {
        const QList<je::GitCommitInfo> commits =
            je::parseGitLog(QByteArray("h1|s1|Ann|2025-01-02|Fix it\nh2|s2|Bob|2025-01-01|Start\n").replace('|', '\0'));
        QCOMPARE(commits.size(), 2);
        QCOMPARE(commits[0].subject, QString("Fix it"));
        QCOMPARE(commits[1].author, QString("Bob"));
        const QList<je::GitStash> stashes = je::parseStashList(QByteArray("stash@{0}|On main: wip\n").replace('|', '\0'));
        QCOMPARE(stashes.size(), 1);
        QCOMPARE(stashes[0].name, QString("stash@{0}"));
        QCOMPARE(stashes[0].description, QString("On main: wip"));
    }

    void breakpointOptionsFollowEditsAndSurviveSaving() {
        je::BreakpointStore store;
        store.setLines("C:/p/a.py", {3, 8});
        store.setOptions("C:/p/a.py", 8, {"x > 1", "", ""});
        store.applyEdit("C:/p/a.py", {0, 0, 0, 2, true});
        QCOMPARE(store.lines("C:/p/a.py"), (QList<int>{5, 10}));
        QCOMPARE(store.options("C:/p/a.py", 10).condition, QString("x > 1"));
        QVERIFY(store.options("C:/p/a.py", 8).isEmpty());
        store.setOptions("C:/p/a.py", 5, {"", "3", "hit\tnow"});
        je::BreakpointStore other;
        other.load(store.save());
        QCOMPARE(other.lines("C:/p/a.py"), (QList<int>{5, 10}));
        QCOMPARE(other.options("C:/p/a.py", 10).condition, QString("x > 1"));
        QCOMPARE(other.options("C:/p/a.py", 5).logMessage, QString("hit now"));
        other.toggle("C:/p/a.py", 10);
        QVERIFY(other.options("C:/p/a.py", 10).isEmpty());
        QSignalSpy muted(&other, &je::BreakpointStore::mutedChanged);
        other.setMuted(true);
        QVERIFY(other.isMuted());
        QCOMPARE(muted.size(), 1);
    }

    void pushOffersEveryRemoteWithOriginFirstChoice() {
        const QStringList remotes = je::parseGitRemotes("upstream\r\norigin\n\n-x\norigin\nfork\n");
        QCOMPARE(remotes, (QStringList{"upstream", "origin", "fork"}));
        QCOMPARE(je::defaultPushRemote(remotes), 1);
        QCOMPARE(je::defaultPushRemote({"fork", "mirror"}), 0);
        QVERIFY(je::parseGitRemotes("").isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestGitExtras)
#include "test_git_extras.moc"
