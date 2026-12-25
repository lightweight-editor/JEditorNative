#include "GitFixture.h"

#include "core/AgentHandoff.h"
#include "core/GitRepository.h"
#include "core/MergeConflicts.h"
#include "ui/ConflictsDialog.h"
#include "ui/MergeDialog.h"

#include <QDir>
#include <QPointer>
#include <QPushButton>
#include <QStandardPaths>
#include <QTreeWidget>

#include <algorithm>

namespace {

constexpr int kGitTimeoutMs = 30000;
using Kind = je::MergeChunk::Kind;

QList<Kind> kinds(const je::ThreeWayMerge& merge) {
    QList<Kind> result;
    for (const auto& chunk : merge.chunks) {
        result.append(chunk.kind);
    }
    return result;
}

// 合併有衝突時 git 以非零結束，所以不用 TestRepo::git / git exits non-zero on a conflicted merge, so TestRepo::git is not used.
int gitExitCode(const QString& root, const QStringList& arguments) {
    QProcess process;
    process.setWorkingDirectory(root);
    process.start(QStringLiteral("git"), arguments);
    process.closeWriteChannel();
    return process.waitForFinished(kGitTimeoutMs) ? process.exitCode() : -1;
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// main 與 feature 都改了 a.txt、b.txt；main 刪掉 gone.txt 而 feature 修改它（DU）。
// main and feature both change a.txt and b.txt; main deletes gone.txt while feature edits it (DU).
void makeConflicts(const TestRepo& repo) {
    repo.git({"init", "-b", "main"});
    repo.git({"config", "user.email", "test@example.invalid"});
    repo.git({"config", "user.name", "Unit Tests"});
    repo.git({"config", "commit.gpgsign", "false"});
    repo.git({"config", "core.autocrlf", "false"});
    repo.write("a.txt", "1\n2\n3\n");
    repo.write("b.txt", "1\n2\n3\n4\n5\n6\n7\n");
    repo.write("gone.txt", "keep\n");
    repo.git({"add", "."});
    repo.git({"commit", "-q", "-m", "base"});
    repo.git({"checkout", "-q", "-b", "feature"});
    repo.write("a.txt", "1\nTHEIRS\n3\n");
    repo.write("b.txt", "1\nB-THEIRS\n3\n4\n5\nsix-theirs\n7\n");
    repo.write("gone.txt", "theirs edit\n");
    repo.git({"commit", "-q", "-am", "feature"});
    repo.git({"checkout", "-q", "main"});
    repo.write("a.txt", "1\nYOURS\n3\n");
    repo.write("b.txt", "1\nB-YOURS\n3\nfour-yours\n5\n6\n7\n");
    repo.git({"rm", "-q", "gone.txt"});
    repo.git({"commit", "-q", "-am", "main"});
    QCOMPARE(gitExitCode(repo.dir.path(), {"-c", "merge.conflictStyle=diff3", "merge", "feature"}), 1);
}

int conflictedFiles(const je::GitRepository& repository) {
    const auto& files = repository.status().files;
    return static_cast<int>(std::count_if(files.cbegin(), files.cend(), [](const je::GitFileStatus& file) { return file.conflicted; }));
}

}  // namespace

class TestMergeConflicts : public QObject {
    Q_OBJECT

private slots:
    void identicalChangesMergeWithoutConflict() {
        const auto merge = je::mergeThreeWay("a\nb\nc\n", "a\nB\nc\n", "a\nB\nc\n");
        QCOMPARE(merge.conflicts(), 0);
        QCOMPARE(kinds(merge), (QList<Kind>{Kind::Unchanged, Kind::Both, Kind::Unchanged}));
        QCOMPARE(je::mergedText(merge, {}), QString("a\nB\nc\n"));
    }

    void oneSidedChangesAreTakenAutomatically() {
        const auto merge = je::mergeThreeWay("1\n2\n3\n4\n5\n", "1\nX\n3\n4\n5\n", "1\n2\n3\n5\nY\n");
        QCOMPARE(merge.conflicts(), 0);
        QCOMPARE(je::mergedText(merge, {}), QString("1\nX\n3\n5\nY\n"));
        const auto& theirs = merge.chunks.at(3);
        QCOMPARE(theirs.kind, Kind::Theirs);
        QCOMPARE(theirs.base, QStringList{"4"});
        QVERIFY(theirs.theirs.isEmpty());
        const auto& insertion = merge.chunks.at(5);
        QCOMPARE(insertion.kind, Kind::Theirs);
        QCOMPARE(insertion.theirs, QStringList{"Y"});
        QCOMPARE(insertion.theirsStart, 4);
        QCOMPARE(insertion.yoursStart, 5);
    }

    void overlappingChangesConflict() {
        const auto merge = je::mergeThreeWay("a\nb\nc\nd\n", "a\nB1\nB2\nc\nd\n", "a\nb2\nc\nD\n");
        QCOMPARE(kinds(merge), (QList<Kind>{Kind::Unchanged, Kind::Conflict, Kind::Unchanged, Kind::Theirs, Kind::Unchanged}));
        const auto& conflict = merge.chunks.at(1);
        QCOMPARE(conflict.base, QStringList{"b"});
        QCOMPARE(conflict.yours, (QStringList{"B1", "B2"}));
        QCOMPARE(conflict.theirs, QStringList{"b2"});
        QCOMPARE(conflict.merged(), QStringList{"b"});
        QCOMPARE(merge.chunks.at(3).yoursStart, 4);
        QCOMPARE(je::mergedText(merge, {"HEAD", {}, "feature", false}),
                 QString("a\n<<<<<<< HEAD\nB1\nB2\n=======\nb2\n>>>>>>> feature\nc\nD\n"));
        QCOMPARE(je::mergedText(merge, {"HEAD", "base", "feature", true}),
                 QString("a\n<<<<<<< HEAD\nB1\nB2\n||||||| base\nb\n=======\nb2\n>>>>>>> feature\nc\nD\n"));
    }

    void touchingChangesAndSameInsertionConflict() {
        // 一邊改第 2 行、另一邊改第 3 行：相鄰也算衝突，和 git 一樣 / Changes to adjacent lines conflict, as in git.
        QCOMPARE(je::mergeThreeWay("1\n2\n3\n4\n", "1\nX\n3\n4\n", "1\n2\nY\n4\n").conflicts(), 1);
        // 在同一處插入不同內容 / Different insertions at the same place.
        const auto merge = je::mergeThreeWay("a\n", "a\nx\n", "a\ny\n");
        QCOMPARE(merge.conflicts(), 1);
        QVERIFY(merge.chunks.at(1).base.isEmpty());
        QCOMPARE(je::mergedText(merge, {}), QString("a\n<<<<<<<\nx\n=======\ny\n>>>>>>>\n"));
        // 共同祖先不存在（兩邊都新增）/ No common ancestor (both added).
        QCOMPARE(je::mergeThreeWay("", "same\n", "same\n").conflicts(), 0);
    }

    void conflictMarkersAreParsed() {
        const QString twoWay = "top\n<<<<<<< HEAD\nmine\n=======\ntheirs\nmore\n>>>>>>> feature\nend\n";
        const auto parsed = je::parseConflictMarkers(twoWay);
        QCOMPARE(kinds(parsed), (QList<Kind>{Kind::Unchanged, Kind::Conflict, Kind::Unchanged}));
        QCOMPARE(parsed.chunks.at(1).yours, QStringList{"mine"});
        QCOMPARE(parsed.chunks.at(1).theirs, (QStringList{"theirs", "more"}));
        QCOMPARE(parsed.chunks.at(2).yoursStart, 2);
        QCOMPARE(parsed.chunks.at(2).theirsStart, 3);

        const QString diff3 = "<<<<<<< ours\r\nA\r\n||||||| merged common ancestors\r\nbase\r\n=======\r\nB\r\n>>>>>>> theirs\r\n";
        const auto withBase = je::parseConflictMarkers(diff3);
        QCOMPARE(withBase.conflicts(), 1);
        QCOMPARE(withBase.chunks.first().base, QStringList{"base\r"});

        // 沒有收尾、或標記長度不對的都是一般文字 / Unfinished blocks and wrong-length markers are plain text.
        QCOMPARE(je::parseConflictMarkers("<<<<<<< a\nx\n=======\ny\n").conflicts(), 0);
        QCOMPARE(je::parseConflictMarkers("<<<<<<<< a\nx\n=======\ny\n>>>>>>> b\n").conflicts(), 0);

        const auto merge = je::mergeThreeWay("a\nb\nc\n", "a\nX\nc\n", "a\nY\nc\n");
        const auto roundTrip = je::parseConflictMarkers(je::mergedText(merge, {"HEAD", "base", "other", true}));
        QCOMPARE(roundTrip.conflicts(), 1);
        QCOMPARE(roundTrip.chunks.at(1).yours, QStringList{"X"});
        QCOMPARE(roundTrip.chunks.at(1).base, QStringList{"b"});
        QCOMPARE(roundTrip.chunks.at(1).theirs, QStringList{"Y"});
    }

    void sidesAndResolutionCommandsFollowTheStatusLetters() {
        using Change = je::ConflictChange;
        QCOMPARE(je::conflictSides('U', 'U'), (je::ConflictSides{Change::Modified, Change::Modified}));
        QCOMPARE(je::conflictSides('D', 'U'), (je::ConflictSides{Change::Deleted, Change::Modified}));
        QCOMPARE(je::conflictSides('A', 'A'), (je::ConflictSides{Change::Added, Change::Added}));
        QVERIFY(!je::canMergeConflict(je::conflictSides('U', 'D')));
        QVERIFY(je::canMergeConflict(je::conflictSides('A', 'A')));
        const auto take = je::conflictResolutionCommands("a b.py", je::ConflictSide::Theirs, true);
        QCOMPARE(take.size(), 2);
        QCOMPARE(take.at(0), (QStringList{"--literal-pathspecs", "checkout", "--theirs", "--", "a b.py"}));
        QCOMPARE(take.at(1), (QStringList{"--literal-pathspecs", "add", "--", "a b.py"}));
        const auto remove = je::conflictResolutionCommands("x", je::ConflictSide::Yours, false);
        QCOMPARE(remove, (QList<QStringList>{{"--literal-pathspecs", "rm", "--force", "--quiet", "--", "x"}}));
        static const char listed[] = "100644 aaa 1\tx\0" "120000 ccc 3\tx\0";
        const auto stages = je::parseUnmergedStages(QByteArray(listed, sizeof(listed) - 1));
        QVERIFY(stages.has(je::ConflictStages::kBase));
        QVERIFY(!stages.has(je::ConflictStages::kYours));
        QCOMPARE(stages.mode[je::ConflictStages::kTheirs], QByteArray("120000"));
        QVERIFY(je::parseUnmergedStages({}).isEmpty());
    }

    /// 交給代理的說明寫得出是哪個操作、哪些檔案，以及兩邊各是什麼 / The text for an agent tells the operation, the files and what each side is.
    void theAgentLearnsWhereBothSidesComeFrom() {
        if (QStandardPaths::findExecutable(QStringLiteral("git")).isEmpty()) {
            QSKIP("git is not on PATH");
        }
        TestRepo repo;
        makeConflicts(repo);
        const auto subject = [&repo](const char* commit) { return QString::fromUtf8(repo.git({"log", "-1", "--format=%h %s", commit})).trimmed(); };
        const QString ours = subject("main");
        const QString theirs = subject("feature");
        je::ConflictOrigin origin = je::readConflictOrigin(repo.context());
        QCOMPARE(origin, (je::ConflictOrigin{je::GitOperation::Merge, "main (" + ours + ")", "feature (" + theirs + ")"}));
        const QString text = je::conflictsText(je::readGitSnapshot(repo.context()).status.files, origin);
        QVERIFY2(text.startsWith("Merging feature (" + theirs + ") into main (" + ours + ") stopped at conflicts in these files:\n- a.txt: changed on both sides\n"), qPrintable(text));
        QVERIFY2(text.contains("- gone.txt: deleted in ours, changed in theirs\n"), qPrintable(text));
        QVERIFY(je::conflictsText({}, origin).isEmpty());

        repo.git({"merge", "--abort"});
        repo.git({"checkout", "-q", "feature"});
        // 變基時兩邊和直覺相反：ours 是新的底 / In a rebase the sides are the other way round: ours is the new base.
        QCOMPARE(gitExitCode(repo.dir.path(), {"rebase", "main"}), 1);
        origin = je::readConflictOrigin(repo.context());
        QCOMPARE(origin, (je::ConflictOrigin{je::GitOperation::Rebase, ours, "feature (" + theirs + ")"}));
        repo.git({"rebase", "--abort"});
        repo.git({"checkout", "-q", "main"});
        QCOMPARE(gitExitCode(repo.dir.path(), {"cherry-pick", "feature"}), 1);
        origin = je::readConflictOrigin(repo.context());
        QCOMPARE(origin, (je::ConflictOrigin{je::GitOperation::CherryPick, "main (" + ours + ")", theirs}));
        repo.git({"cherry-pick", "--abort"});
        // 取回暫存的修改時沒有進行中的操作 / Bringing back a stash leaves no operation in progress.
        repo.write("a.txt", "1\nstashed\n3\n");
        repo.git({"stash"});
        repo.write("a.txt", "1\nlater\n3\n");
        repo.git({"commit", "-q", "-am", "later"});
        QCOMPARE(gitExitCode(repo.dir.path(), {"stash", "pop"}), 1);
        origin = je::readConflictOrigin(repo.context());
        QVERIFY(origin.operation == je::GitOperation::None && origin.theirs.isEmpty());
        QVERIFY(je::conflictsText(je::readGitSnapshot(repo.context()).status.files, origin).contains("Theirs (before >>>>>>>) is the saved changes."));
    }

    void conflictsAreHandedToAnAgent() {
        if (QStandardPaths::findExecutable(QStringLiteral("git")).isEmpty()) {
            QSKIP("git is not on PATH");
        }
        TestRepo repo;
        makeConflicts(repo);
        je::GitRepository repository;
        repository.setProjectRoot(repo.dir.path());
        QTRY_COMPARE_WITH_TIMEOUT(conflictedFiles(repository), 3, kGitTimeoutMs);
        QPointer<je::ConflictsDialog> dialog = new je::ConflictsDialog(nullptr, &repository, {});
        QSignalSpy sent(dialog, &je::ConflictsDialog::sendRequested);
        dialog->show();
        dialog->findChild<QPushButton*>("sendConflicts")->click();
        QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 1, kGitTimeoutMs);
        QCOMPARE(sent.first().first().toString().count("\n- "), 3);
        QTRY_VERIFY(dialog.isNull());
        // 只是說明，什麼都沒改 / It only describes; nothing changed.
        QCOMPARE(conflictedFiles(repository), 3);
    }

    // 只在測試自己建立的暫存倉庫裡動作 / Only ever touches a temporary repository the test creates.
    void realConflictsAreResolvedThroughTheDialogs() {
        if (QStandardPaths::findExecutable(QStringLiteral("git")).isEmpty()) {
            QSKIP("git is not on PATH");
        }
        TestRepo repo;
        QVERIFY(repo.dir.isValid());
        makeConflicts(repo);
        const QDir root(repo.dir.path());

        const auto markers = je::parseConflictMarkers(QString::fromUtf8(readFile(root.filePath("a.txt"))));
        QCOMPARE(markers.conflicts(), 1);
        QCOMPARE(markers.chunks.at(1).yours, QStringList{"YOURS"});
        QCOMPARE(markers.chunks.at(1).base, QStringList{"2"});
        QCOMPARE(markers.chunks.at(1).theirs, QStringList{"THEIRS"});
        const auto versions = je::loadMergeVersions(repo.context(), "b.txt");
        QVERIFY2(versions.error.isEmpty(), qPrintable(versions.error));
        QCOMPARE(versions.base, QString("1\n2\n3\n4\n5\n6\n7\n"));
        QVERIFY(!je::loadMergeVersions(repo.context(), "gone.txt").error.isEmpty());

        je::GitRepository repository;
        repository.setProjectRoot(root.path());
        QTRY_COMPARE_WITH_TIMEOUT(conflictedFiles(repository), 3, kGitTimeoutMs);

        QPointer<je::ConflictsDialog> conflicts = new je::ConflictsDialog(nullptr, &repository, {});
        auto* list = conflicts->findChild<QTreeWidget*>("conflictFiles");
        QCOMPARE(list->topLevelItemCount(), 3);
        const auto choose = [&](const QString& path, const char* button) {
            list->clearSelection();
            list->findItems(path, Qt::MatchExactly).value(0)->setSelected(true);
            auto* accept = conflicts->findChild<QPushButton*>(button);
            QTRY_VERIFY_WITH_TIMEOUT(accept->isEnabled(), kGitTimeoutMs);
            accept->click();
        };
        choose("a.txt", "acceptTheirs");
        QTRY_COMPARE_WITH_TIMEOUT(conflictedFiles(repository), 2, kGitTimeoutMs);
        QCOMPARE(readFile(root.filePath("a.txt")), QByteArray("1\nTHEIRS\n3\n"));
        choose("gone.txt", "acceptYours");
        QTRY_COMPARE_WITH_TIMEOUT(conflictedFiles(repository), 1, kGitTimeoutMs);
        QVERIFY(!QFile::exists(root.filePath("gone.txt")));

        QPointer<je::MergeDialog> merge = new je::MergeDialog(nullptr, &repository, "b.txt", {});
        QTRY_VERIFY_WITH_TIMEOUT(merge->isLoaded(), kGitTimeoutMs);
        QCOMPARE(merge->conflictCount(), 1);
        QCOMPARE(merge->resultText(), versions.base);
        merge->applyNonConflicting();
        QCOMPARE(merge->unresolvedCount(), 1);
        merge->selectConflict(1);
        merge->resolveCurrent(je::MergeDialog::Choice::Right);
        const QString expected = "1\nB-THEIRS\n3\nfour-yours\n5\nsix-theirs\n7\n";
        QCOMPARE(merge->resultText(), expected);
        QCOMPARE(merge->unresolvedCount(), 0);
        merge->findChild<QPushButton*>("applyMerge")->click();
        QTRY_VERIFY_WITH_TIMEOUT(merge.isNull(), kGitTimeoutMs);
        QCOMPARE(QString::fromUtf8(readFile(root.filePath("b.txt"))), expected);
        QTRY_COMPARE_WITH_TIMEOUT(conflictedFiles(repository), 0, kGitTimeoutMs);
        // 全部解決後衝突清單自動關閉 / The conflict list closes itself once everything is resolved.
        QTRY_VERIFY_WITH_TIMEOUT(conflicts.isNull(), kGitTimeoutMs);
        QVERIFY(repo.git({"diff", "--name-only", "--diff-filter=U"}).isEmpty());
    }
};

QTEST_MAIN(TestMergeConflicts)
#include "test_merge_conflicts.moc"
