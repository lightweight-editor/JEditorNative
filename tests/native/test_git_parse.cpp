#include "core/GitParse.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using je::LineChange;
using je::LineChangeKind;

namespace {

constexpr int kDiffLimit = 1000;

QByteArray nulJoined(const QList<QByteArray>& records) {
    QByteArray result;
    for (const QByteArray& record : records) {
        result.append(record).append('\0');
    }
    return result;
}

QStringList lines(const char* text) {
    return QString::fromUtf8(text).split(u'\n');
}

}  // namespace

class TestGitParse : public QObject {
    Q_OBJECT

private slots:
    void statusReadsTheBranchAndEveryKindOfEntry() {
        const QByteArray output = nulJoined({
            "# branch.oid 1234abcd",
            "# branch.head dev",
            "# branch.upstream origin/dev",
            "# branch.ab +2 -1",
            "1 .M N... 100644 100644 100644 aaaa bbbb src/main.py",
            "1 A. N... 000000 100644 100644 0000 cccc with space.txt",
            "2 R. N... 100644 100644 100644 dddd eeee R100 new name.py",
            "old name.py",
            "u UU N... 100644 100644 100644 100644 f1 f2 f3 conflict.py",
            "? notes/todo.md",
        });
        const je::GitStatus status = je::parseGitStatus(output);
        QCOMPARE(status.branch, QString("dev"));
        QCOMPARE(status.upstream, QString("origin/dev"));
        QCOMPARE(status.headOid, QString("1234abcd"));
        QCOMPARE(status.ahead, 2);
        QCOMPARE(status.behind, 1);
        QCOMPARE(status.files.size(), 5);
        QCOMPARE(status.files[0].path, QString("src/main.py"));
        QCOMPARE(status.files[0].worktree, 'M');
        QVERIFY(!status.files[0].isStaged());
        QCOMPARE(status.files[1].path, QString("with space.txt"));
        QVERIFY(status.files[1].isAdded());
        QCOMPARE(status.files[2].path, QString("new name.py"));
        QCOMPARE(status.files[2].originalPath, QString("old name.py"));
        QVERIFY(status.files[3].conflicted);
        QCOMPARE(status.files[3].path, QString("conflict.py"));
        QVERIFY(status.files[4].untracked);
        QCOMPARE(status.files[4].path, QString("notes/todo.md"));
    }

    void aDetachedHeadBeforeTheFirstCommitHasNoNames() {
        const je::GitStatus status = je::parseGitStatus(nulJoined({"# branch.oid (initial)", "# branch.head (detached)"}));
        QVERIFY(status.branch.isEmpty());
        QVERIFY(status.headOid.isEmpty());
        QVERIFY(status.files.isEmpty());
    }

    void branchesSplitIntoLocalAndRemote() {
        QByteArray output("*|refs/heads/main|origin/main\n"
                          " |refs/heads/feature/x|\n"
                          " |refs/remotes/origin/HEAD|\n"
                          " |refs/remotes/origin/main|\n");
        output.replace('|', '\0');
        const QList<je::GitBranch> branches = je::parseGitBranches(output);
        QCOMPARE(branches.size(), 3);
        QCOMPARE(branches[0].name, QString("main"));
        QVERIFY(branches[0].current);
        QCOMPARE(branches[0].upstream, QString("origin/main"));
        QCOMPARE(branches[1].name, QString("feature/x"));
        QVERIFY(!branches[1].remote);
        QCOMPARE(branches[2].name, QString("origin/main"));
        QVERIFY(branches[2].remote);
    }

    void operationsAreDetectedFromMarkerFiles() {
        QTemporaryDir dir;
        QCOMPARE(je::detectGitOperation(dir.path()), je::GitOperation::None);
        QFile merge(dir.filePath("MERGE_HEAD"));
        QVERIFY(merge.open(QIODevice::WriteOnly));
        merge.close();
        QCOMPARE(je::detectGitOperation(dir.path()), je::GitOperation::Merge);
        QVERIFY(QDir(dir.path()).mkdir("rebase-merge"));
        QCOMPARE(je::detectGitOperation(dir.path()), je::GitOperation::Rebase);
    }

    void identicalTextHasNoChanges() {
        QVERIFY(je::diffLines(lines("a\nb\nc"), lines("a\nb\nc"), kDiffLimit).isEmpty());
        QVERIFY(je::diffLines({}, {}, kDiffLimit).isEmpty());
    }

    void addedModifiedAndDeletedLinesAreTold() {
        const QList<LineChange> changes = je::diffLines(lines("a\nb\nc\nd\ne\nf"), lines("a\nB\nc\nnew1\nnew2\nd\nf"), kDiffLimit);
        const QList<LineChange> expected = {
            {1, 1, LineChangeKind::Modified},
            {3, 2, LineChangeKind::Added},
            {6, 0, LineChangeKind::Deleted},
        };
        QCOMPARE(changes, expected);
    }

    void deletionsAtTheEdgesAreMarked() {
        const QList<LineChange> top = je::diffLines(lines("x\na\nb"), lines("a\nb"), kDiffLimit);
        QCOMPARE(top, (QList<LineChange>{{0, 0, LineChangeKind::Deleted}}));
        const QList<LineChange> bottom = je::diffLines(lines("a\nb\nx"), lines("a\nb"), kDiffLimit);
        QCOMPARE(bottom, (QList<LineChange>{{2, 0, LineChangeKind::Deleted}}));
    }

    void aNewFileIsAllAdded() {
        const QList<LineChange> changes = je::diffLines({}, lines("a\nb"), kDiffLimit);
        QCOMPARE(changes, (QList<LineChange>{{0, 2, LineChangeKind::Added}}));
    }

    void tooManyDifferencesGiveUp() {
        QStringList base;
        QStringList current;
        for (int i = 0; i < 50; ++i) {
            base.append(QString::number(i));
            current.append(QStringLiteral("x%1").arg(i));
        }
        QVERIFY(je::diffLines(base, current, 10).isEmpty());
        QCOMPARE(je::diffLines(base, current, kDiffLimit).size(), 1);
    }
};

QTEST_GUILESS_MAIN(TestGitParse)
#include "test_git_parse.moc"
