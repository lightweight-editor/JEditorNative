// 審查：修改的識別、還原到正確的位置，以及 200 個檔案只用鍵盤看完。
// Reviewing: identifying changes, reverting in the right place, and getting through 200 files with the keyboard alone.
#include "core/Checkpoints.h"
#include "core/Review.h"
#include "core/ReviewComments.h"
#include "ui/DiffView.h"
#include "ui/ReviewPanel.h"

#include "GitFixture.h"

#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFutureWatcher>
#include <QLabel>
#include <QListView>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTextBlock>
#include <QTimer>
#include <QToolButton>

namespace {

constexpr int kManyChangesMs = 90000;

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray numbered(int count, const QByteArray& prefix = "line ") {
    QByteArray text;
    for (int i = 0; i < count; ++i) {
        text += prefix + QByteArray::number(i) + '\n';
    }
    return text;
}

const je::ReviewFile* fileOf(const je::Review& review, const QString& path) {
    for (const je::ReviewFile& file : review.files) {
        if (file.change.path == path) {
            return &file;
        }
    }
    return nullptr;
}

struct PanelFixture {
    je::CheckpointQueue queue;
    je::ReviewCommentStore comments;
    QStringList sent;
    QStringList opened;
    QStringList messages;
    QSet<QString> unsaved;
    QList<je::Diagnostic> problems;
    QHash<QString, QList<je::CoverageMark>> marks;
    bool checked = true;
    je::ReviewPanel panel;

    PanelFixture(const QString& store, const QString& project)
        : queue(store), comments(&queue), panel(&queue, &comments, {[this](const QString& path, int line) { opened.append(QStringLiteral("%1:%2").arg(path).arg(line)); },
                                       [this](const QString& path) { return unsaved.contains(path); },
                                       [this](const QString& text) { sent.append(text); },
                                       [this](const QString&, const QString&, const je::ReviewPanel::ProblemsReady& ready) { ready(problems, checked); },
                                       [this](const QString& path, bool*) { return marks.value(path); }}, nullptr) {
        QObject::connect(&panel, &je::ReviewPanel::message, &panel, [this](const QString& text) { messages.append(text); });
        queue.setProject(project);
        panel.resize(1200, 700);
        panel.show();
        panel.setFocus();
    }

    /// 背景的 git 還在專案資料夾裡時刪不掉它 / The project folder cannot be removed while a background git is in it.
    ~PanelFixture() {
        panel.hide();
        queue.run(nullptr, [](const je::CheckpointStore&, const QString&) {});
        if (!QTest::qWaitFor([this] { return !queue.findChild<QFutureWatcherBase*>(); }, 20000)) {
            QTest::qFail("Review jobs did not finish before teardown", __FILE__, __LINE__);
        }
    }

    void openProject(const TestRepo& repo) {
        queue.setProject(repo.dir.path());
        comments.reset();
        panel.reset();
    }

    /// 送給有焦點的元件，和使用者按鍵一樣 / Sent to the focused widget, as a real key press is.
    void press(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QWidget* focus = panel.focusWidget() != nullptr ? panel.focusWidget() : &panel;
        QTest::keyClick(focus, key, modifiers);
    }
};

}  // namespace

class TestReview : public QObject {
    Q_OBJECT

    QTemporaryDir store_;

    je::CheckpointStore open(const TestRepo& repo) { return je::openCheckpointStore(repo.context(), store_.path(), nullptr); }

    void checkSavedReview(const QString& action, const je::CheckpointStore& store, const QString& tree) {
        const auto points = je::checkpoints(store);
        if (action == "mark") {
            QCOMPARE(je::readReview(store, {}).seen.size(), 1);
        } else if (action == "finish") {
            QCOMPARE(points.size(), 1);
            QCOMPARE(points.first().tree, tree);
            QCOMPARE(points.first().kind, je::Checkpoint::Kind::Reviewed);
        } else {
            const auto saved = je::readReviewComments(read(store.folder + "/comments.json"));
            QCOMPARE(saved.size(), 1);
            QCOMPARE(saved.first().text, QString("Please check the total"));
            QCOMPARE(saved.first().note, QString("Checked twice"));
            QVERIFY(saved.first().handled);
            QCOMPARE(points.size(), 1);
            QCOMPARE(points.first().tree, tree);
        }
    }

private slots:
    void handoffClassifiesFilesAndChecksBothRenamePaths() {
        TestRepo repo;
        repo.init();
        const auto store = open(repo);
        const auto point = je::recordCheckpoint(store, je::snapshotTree(store, nullptr), je::Checkpoint::Kind::Handoff);
        QVERIFY(point);
        repo.write("added.txt", "new\n");
        repo.write("other.txt", "first\n");
        const QString confirmed = je::snapshotTree(store, nullptr);
        QVERIFY(QFile::remove(repo.dir.filePath("added.txt")));
        repo.write("other.txt", "again\n");
        QVERIFY(QFile::rename(repo.dir.filePath("example.txt"), repo.dir.filePath("moved.txt")));
        je::ReviewRequest request{je::ReviewBase::Point, point->tree, point->time};
        request.scope = {"example.txt", "other.txt"};
        request.confirmedTree = confirmed;
        const auto review = je::readReview(store, request);
        QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
        QCOMPARE(review.from, confirmed);
        QCOMPARE(review.outside, 1);
        QCOMPARE(review.files.size(), 3);
        for (const auto& file : review.files) {
            QCOMPARE(file.progress, file.change.path == "moved.txt" ? je::ReviewProgress::New :
                                    file.change.path == "other.txt" ? je::ReviewProgress::Again : je::ReviewProgress::Restored);
        }
        request.confirmedTree = QString(40, u'a');
        QVERIFY(!je::readReview(store, request).error.isEmpty());
        request.confirmedTree.clear();
        request.scope = {"moved.txt", "!example.txt", "other.txt"};
        const auto full = je::readReview(store, request);
        QCOMPARE(full.outside, 1);
        QCOMPARE(full.files.first().scope, -1);
        QCOMPARE(je::scopeMatch({"src/", "!src/a"}, "src/a"), -1);
        QCOMPARE(je::scopeMatch({"src/"}, "src2/a"), 0);
        QCOMPARE(je::scopeMatch({"!src/"}, "other"), 1);
        QCOMPARE(je::scopeMatch({}, "other"), 1);
    }

    void handoffDoesNotMoveTheLastReview() {
        TestRepo repo;
        repo.init();
        const auto store = open(repo);
        const auto reviewed = je::finishReview(store, je::headTree(store));
        QVERIFY(reviewed);
        repo.write("notes.txt", "in progress\n");
        const auto before = je::recordCheckpoint(store, je::snapshotTree(store, nullptr), je::Checkpoint::Kind::Handoff);
        QVERIFY(before);
        const je::ReviewRequest request{je::ReviewBase::Point, before->tree, before->time};
        repo.write("example.txt", "fixed\n");
        repo.git({"commit", "-am", "fix"});
        repo.write("added.txt", "new\n");
        const auto after = je::readReview(store, request);
        QVERIFY2(after.error.isEmpty(), qPrintable(after.error));
        QCOMPARE(after.files.size(), 2);
        QVERIFY(fileOf(after, "example.txt") != nullptr);
        QVERIFY(fileOf(after, "added.txt") != nullptr);
        const auto full = je::readReview(store, {});
        QCOMPARE(full.from, reviewed->tree);
        QVERIFY(fileOf(full, "notes.txt") != nullptr);

        const auto later = je::recordCheckpoint(store, before->tree, je::Checkpoint::Kind::Handoff, {}, before->time.addDays(6));
        QVERIFY(later);
        je::pruneCheckpoints(store, 5, je::CheckpointQueue::kDefaultMaxBytes, later->time);
        const auto expired = je::readReview(store, request);
        QVERIFY(!expired.error.isEmpty());
        QVERIFY(expired.from.isEmpty());
        QCOMPARE(je::readReview(store, {je::ReviewBase::Point, later->tree, later->time}).from, before->tree);
        QCOMPARE(je::readReview(store, {}).from, reviewed->tree);
    }

    void changesAreIdentifiedByContent() {
        const auto before = je::reviewHunks("a.py", "a\nb\nc\nd\n", "a\nB\nc\nd\n");
        QCOMPARE(before.size(), 1);
        // 前面多了一行，同一處修改的識別碼不變 / The same change keeps its id when lines are added above it.
        const auto moved = je::reviewHunks("a.py", "a\nb\nc\nd\n", "new\na\nB\nc\nd\n");
        QCOMPARE(moved.size(), 2);
        QCOMPARE(moved[1].id, before[0].id);
        QVERIFY(je::reviewHunks("a.py", "a\nb\nc\nd\n", "a\nBB\nc\nd\n")[0].id != before[0].id);
        QVERIFY(je::reviewHunks("b.py", "a\nb\nc\nd\n", "a\nB\nc\nd\n")[0].id != before[0].id);
        // 相同的修改出現兩次，看過一次不算看過兩次 / Two equal changes are two things to look at.
        const auto twice = je::reviewHunks("a.py", "x\nk\nx\n", "y\nk\ny\n");
        QCOMPARE(twice.size(), 2);
        QVERIFY(twice[0].id != twice[1].id);
        const QByteArray remaining = "x\nk\ny\n";
        QVERIFY(!je::withoutHunk(remaining, "a.py", "x\nk\nx\n", twice[0].id));
        QCOMPARE(je::withoutHunk(remaining, "a.py", "x\nk\nx\n", twice[1].id).value_or(""), QByteArray("x\nk\nx\n"));
    }

    void oneChangeIsTakenOutAndNothingElse_data() {
        QTest::addColumn<QByteArray>("before");
        QTest::addColumn<QByteArray>("disk");
        QTest::addColumn<QByteArray>("expected");
        QTest::newRow("unix") << QByteArray("a\nb\nc\n") << QByteArray("a\nB\nc\nd\n") << QByteArray("a\nb\nc\nd\n");
        QTest::newRow("windows") << QByteArray("a\nb\nc\n") << QByteArray("a\r\nB\r\nc\r\nd\r\n") << QByteArray("a\r\nb\r\nc\r\nd\r\n");
        QTest::newRow("bom") << QByteArray("a\nb\nc\n") << QByteArray("\xEF\xBB\xBF" "a\r\nB\r\nc\r\nd\r\n") << QByteArray("\xEF\xBB\xBF" "a\r\nb\r\nc\r\nd\r\n");
        QTest::newRow("deleted lines come back") << QByteArray("a\nb\nc") << QByteArray("a\r\nc") << QByteArray("a\r\nb\r\nc");
        QTest::newRow("end without newline") << QByteArray("a\nk") << QByteArray("a\r\nk\r\nx") << QByteArray("a\r\nk");
        QTest::newRow("added at the end") << QByteArray("a\nk\nz") << QByteArray("a\r\nk") << QByteArray("a\r\nk\r\nz");
        QTest::newRow("mixed endings stay") << QByteArray("a\nb\nc\nd\n") << QByteArray("a\r\nB\r\nc\nd\r\n") << QByteArray("a\r\nb\r\nc\nd\r\n");
    }

    void oneChangeIsTakenOutAndNothingElse() {
        QFETCH(QByteArray, before);
        QFETCH(QByteArray, disk);
        const auto hunks = je::reviewHunks("f", je::reviewText(before), je::reviewText(disk));
        QVERIFY(!hunks.isEmpty());
        QTEST(je::withoutHunk(disk, "f", je::reviewText(before), hunks.first().id).value_or("nothing"), "expected");
    }

    void aRevertFindsTheChangeAgainOrDoesNothing() {
        const QString before = QString::fromUtf8(numbered(40));
        QByteArray shown = numbered(40);
        shown.replace("line 20\n", "changed\n");
        const QByteArray id = je::reviewHunks("f", before, QString::fromUtf8(shown)).first().id;
        // 代理又在前面加了兩行 / Meanwhile two lines were added above.
        const QByteArray expected = "new 1\nnew 2\n" + numbered(40);
        QCOMPARE(je::withoutHunk("new 1\nnew 2\n" + shown, "f", before, id), std::optional(expected));
        // 同一處又被改了 / The same place was changed again.
        QByteArray other = shown;
        other.replace("changed\n", "changed again\n");
        QVERIFY(!je::withoutHunk(other, "f", before, id).has_value());
        QVERIFY(!je::withoutHunk(numbered(40), "f", before, id).has_value());
    }

    void theReviewStartsFromTheLastOne() {
        TestRepo repo;
        repo.init();
        const je::CheckpointStore store = open(repo);
        je::Review review = je::readReview(store, {});
        QCOMPARE(review.files.size(), 2);
        QVERIFY(!review.reviewed);
        QCOMPARE(fileOf(review, "example.txt")->hunks.size(), 2);
        QVERIFY(je::saveSeen(store, {review.files[0].hunks[0].id}));
        QCOMPARE(je::readReview(store, {}).seen.size(), 1);
        QVERIFY(je::finishReview(store, review.to));
        review = je::readReview(store, {});
        QVERIFY(review.reviewed);
        QVERIFY(review.files.isEmpty() && review.seen.isEmpty());
        // 之後的修改，即使已經提交，也會出現 / Later changes show up even when they were committed.
        repo.write("later.py", "x = 1\n");
        repo.git({"add", "-A"});
        repo.git({"commit", "-m", "by an agent"});
        review = je::readReview(store, {});
        QCOMPARE(review.files.size(), 1);
        QCOMPARE(review.files[0].change.path, QString("later.py"));
        QVERIFY(je::readReview(store, {je::ReviewBase::LastCommit, {}}).files.isEmpty());
        QCOMPARE(je::readReview(store, {je::ReviewBase::Point, je::headTree(store)}).files.size(), 0);
    }

    void wholeFilesAreRevertedAndUndone() {
        TestRepo repo;
        repo.init();
        repo.write("gone.txt", "gone\n");
        repo.write("image.bin", QByteArray("\0\1\2", 3));
        repo.write("old name.txt", numbered(30));
        repo.git({"add", "-A"});
        repo.git({"commit", "-m", "more"});
        QVERIFY(QFile::remove(repo.dir.filePath("gone.txt")));
        repo.write("image.bin", QByteArray("\0\3\4\5", 4));
        repo.write("added.txt", "added\n");
        QVERIFY(QFile::rename(repo.dir.filePath("old name.txt"), repo.dir.filePath("new name.txt")));
        const je::CheckpointStore store = open(repo);
        const je::Review review = je::readReview(store, {});
        QCOMPARE(review.files.size(), 4);
        for (const je::ReviewFile& file : review.files) {
            const QByteArray before = read(repo.dir.filePath(file.change.path));
            const je::RevertResult result = je::revertReviewed(store, file, file.hunks.first().id);
            QVERIFY2(result.error.isEmpty(), qPrintable(file.change.path + result.error));
            QVERIFY(fileOf(je::readReview(store, {}), file.change.path) == nullptr);
            QCOMPARE(je::undoRevert(store, result.files), QString());
            QCOMPARE(read(repo.dir.filePath(file.change.path)), before);
            QVERIFY(fileOf(je::readReview(store, {}), file.change.path) != nullptr);
        }
        // 審查之後又改過的檔案不動 / A file that changed after the review is left alone.
        repo.write("added.txt", "added, then changed\n");
        QVERIFY(!je::revertReviewed(store, *fileOf(review, "added.txt"), {}).error.isEmpty());
        QCOMPARE(read(repo.dir.filePath("added.txt")), QByteArray("added, then changed\n"));
    }

    void revertingAnEditedRenameChecksBothNamesAndCanBeUndone() {
        TestRepo repo;
        repo.init();
        const auto before = numbered(30);
        const auto after = before + "extra\n";
        repo.write("old.txt", before);
        repo.git({"add", "-A"});
        repo.git({"commit", "-m", "before rename"});
        const QString oldPath = repo.dir.filePath("old.txt");
        const QString newPath = repo.dir.filePath("new.txt");
        QVERIFY(QFile::rename(oldPath, newPath));
        repo.write("new.txt", after);
        PanelFixture fixture(store_.path(), repo.dir.path());
        QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
        QTRY_VERIFY(!shown.isEmpty());
        QCOMPARE(fixture.panel.review().files.size(), 1);
        QCOMPARE(fixture.panel.review().files.first().change.kind, je::TreeChange::Kind::Renamed);
        fixture.unsaved.insert("old.txt");
        fixture.press(Qt::Key_R);
        QVERIFY(!fixture.messages.isEmpty());
        QVERIFY(fixture.messages.last().contains("old.txt"));
        QVERIFY(!QFileInfo::exists(oldPath));
        QCOMPARE(read(newPath), after);
        fixture.unsaved.clear();
        fixture.press(Qt::Key_R);
        QTRY_VERIFY(fixture.panel.review().files.isEmpty());
        QCOMPARE(read(oldPath), before);
        QVERIFY(!QFileInfo::exists(newPath));
        fixture.press(Qt::Key_U);
        QTRY_COMPARE(read(newPath), after);
        QVERIFY(!QFileInfo::exists(oldPath));
    }

    // Windows 與 macOS 的磁碟通常不分大小寫：兩個名字是同一個檔案，不能當成「舊檔案又出現了」，更不能刪掉它
    // Disks on Windows and macOS usually ignore case. Both names are one file, which must not pass for "the old file is back", let alone be deleted.
    void aRenameOfNothingButCaseLosesOnlyItsEdits() {
        TestRepo repo;
        repo.init();
        const auto before = numbered(30);
        const auto after = before + "extra\n";
        repo.write("Utils.txt", before);
        repo.git({"add", "-A"});
        repo.git({"commit", "-m", "before rename"});
        const QString path = repo.dir.filePath("utils.txt");
        if (!QFileInfo::exists(path)) {
            QSKIP("this disk tells upper from lower case");
        }
        repo.git({"mv", "Utils.txt", "utils.txt"});
        repo.write("utils.txt", after);
        const je::CheckpointStore store = open(repo);
        const je::Review edited = je::readReview(store, {});
        const auto* file = fileOf(edited, "utils.txt");
        QVERIFY(file != nullptr);
        QCOMPARE(file->change.kind, je::TreeChange::Kind::Renamed);
        const je::RevertResult reverted = je::revertReviewed(store, *file, file->hunks.first().id);
        QVERIFY2(reverted.error.isEmpty(), qPrintable(reverted.error));
        QCOMPARE(read(path), before);
        QCOMPARE(je::undoRevert(store, reverted.files), QString());
        QCOMPARE(read(path), after);
        QVERIFY(je::revertReviewed(store, *file, file->hunks.first().id).error.isEmpty());
        // 剩下的只有名稱，要由 Git 改回去 / Only the name is left, and that takes Git.
        const je::Review named = je::readReview(store, {});
        file = fileOf(named, "utils.txt");
        QVERIFY(file != nullptr);
        const je::RevertResult refused = je::revertReviewed(store, *file, file->hunks.first().id);
        QVERIFY2(refused.error.contains("git mv \"utils.txt\" \"Utils.txt\""), qPrintable(refused.error));
        QVERIFY(refused.files.isEmpty());
        QCOMPARE(read(path), before);
    }

    // 太大的新檔案不會列出來，畫面要說出來 / New files that are too large are not listed, and the window has to say so.
    void skippedNewFilesAreMentioned() {
        TestRepo repo;
        repo.init();
        repo.write("small.txt", "small\n");
        repo.write("huge.log", QByteArray(5 * 1024 * 1024, 'x'));
        PanelFixture fixture(store_.path(), repo.dir.path());
        QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
        QTRY_VERIFY(!shown.isEmpty());
        const auto* notice = fixture.panel.findChild<QLabel*>("reviewNotice");
        QVERIFY(notice != nullptr);
        QVERIFY(fixture.panel.review().skippedFiles);
        QVERIFY(notice->isVisible());
        QVERIFY(notice->text().contains("not shown here"));
        QVERIFY(QFile::remove(repo.dir.filePath("huge.log")));
        fixture.press(Qt::Key_G);
        QTRY_VERIFY(!notice->isVisible());
        QVERIFY(fileOf(fixture.panel.review(), "small.txt") != nullptr);
    }

    void filesOutsideTheProjectAreNeverWritten() {
        TestRepo repo;
        repo.init();
        QVERIFY(QDir().mkpath(repo.dir.filePath("inner")));
        repo.write("inner/a.txt", "a\n");
        repo.git({"add", "-A"});
        repo.git({"commit", "-m", "inner"});
        QTemporaryDir outside;
        QVERIFY(QFile::remove(repo.dir.filePath("inner/a.txt")));
        const je::CheckpointStore store = open(repo);
        const je::Review review = je::readReview(store, {});
        QVERIFY(QDir().rmdir(repo.dir.filePath("inner")));
#ifdef Q_OS_WIN
        QProcess link;
        link.start("cmd", {"/c", "mklink", "/J", QDir::toNativeSeparators(repo.dir.filePath("inner")), QDir::toNativeSeparators(outside.path())});
        QVERIFY(link.waitForFinished() && link.exitCode() == 0);
#else
        QVERIFY(QFile::link(outside.path(), repo.dir.filePath("inner")));
#endif
        QVERIFY(!je::revertReviewed(store, *fileOf(review, "inner/a.txt"), {}).error.isEmpty());
        QVERIFY(QDir(outside.path()).isEmpty());
        QDir().rmdir(repo.dir.filePath("inner"));
    }

    void previewsLeaveLargeFilesForOnDemandReading() {
        TestRepo repo;
        repo.init();
        constexpr int kChunkBytes = 320 * 1024;
        const QByteArray chunk = QByteArray(kChunkBytes, 'x') + '\n';
        repo.write("large-a.txt", chunk);
        repo.write("large-b.txt", chunk);
        repo.write("large-c.txt", chunk + chunk);
        const auto store = open(repo);
        const auto review = je::readReview(store, {});
        QVERIFY2(review.error.isEmpty(), qPrintable(review.error));
        QVERIFY(review.previews.contains("example.txt"));
        QVERIFY(review.previews.contains("large-a.txt"));
        QVERIFY(!review.previews.contains("large-b.txt"));
        QVERIFY(!review.previews.contains("large-c.txt"));
        // 放不下的檔案不能擋住後面的小檔案 / A skipped file leaves room for smaller ones later in the list.
        QCOMPARE(review.previews.value("other.txt").after, QString("changed\n"));
        const auto* file = fileOf(review, "large-b.txt");
        QVERIFY(file && !file->whole);
        const auto texts = je::readReviewTexts(store, file->change);
        QVERIFY(texts.valid);
        QCOMPARE(texts.after, QString::fromUtf8(chunk));
    }

    void nextFileDoesNotWaitForBusyGit() {
        TestRepo repo;
        repo.init();
        PanelFixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), 20000);
        QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
        auto gate = std::make_shared<QSemaphore>();
        fixture.queue.run(nullptr, [gate](const je::CheckpointStore&, const QString&) { (void)gate->tryAcquire(1, 20000); });
        fixture.press(Qt::Key_J);
        const bool ready = QTest::qWaitFor([&shown] { return !shown.isEmpty(); }, 3000);
        gate->release();
        QVERIFY2(ready, "The next file waited for a second Git read");
        QCOMPARE(fixture.panel.currentFile(), 1);
        const auto views = fixture.panel.findChildren<QWidget*>("reviewDiff");
        QVERIFY(std::any_of(views.cbegin(), views.cend(), [](QWidget* view) {
            return view->isVisible() && static_cast<je::DiffView*>(view)->rightEditor()->toPlainText().contains("changed");
        }));
    }

    void twoHundredFilesWithTheKeyboardAlone() {
        TestRepo repo;
        repo.init();
        repo.git({"commit", "-am", "clean"});
        constexpr int kFiles = 200;
        const auto name = [](int i) { return QStringLiteral("file%1.txt").arg(i, 3, 10, QLatin1Char('0')); };
        for (int i = 0; i < kFiles; ++i) {
            repo.write(name(i), i % 10 == 3 ? QByteArray("\0\1", 2) + QByteArray::number(i) : numbered(60, QByteArray::number(i) + " "));
        }
        repo.git({"add", "-A"});
        repo.git({"commit", "-m", "files"});
        for (int i = 0; i < kFiles; ++i) {
            const QString path = repo.dir.filePath(name(i));
            if (i % 10 == 0) {
                QVERIFY(QFile::remove(path));
            } else if (i % 10 == 1) {
                QVERIFY(QFile::rename(path, repo.dir.filePath("moved-" + name(i))));
            } else if (i % 10 == 2) {
                repo.write("added-" + name(i), "a new file\n");
            } else if (i % 10 == 3) {
                repo.write(name(i), QByteArray("\0\2", 2) + QByteArray::number(i));
            } else {
                QByteArray text = numbered(60, QByteArray::number(i) + " ");
                text.replace(QByteArray::number(i) + " 10\n", "first\n").replace(QByteArray::number(i) + " 50\n", "second\n");
                repo.write(name(i), text);
            }
        }
        // 介面執行緒最長停多久 / The longest the UI thread was held.
        qint64 longest = 0;
        QElapsedTimer beat;
        beat.start();
        QTimer pulse;
        connect(&pulse, &QTimer::timeout, this, [&] { longest = std::max(longest, beat.restart()); });
        PanelFixture fixture(store_.path(), repo.dir.path());
        QElapsedTimer clock;
        clock.start();
        QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
        beat.restart();
        pulse.start(1);
        QTRY_VERIFY_WITH_TIMEOUT(!shown.isEmpty(), 20000);
        qInfo("first difference after %lld ms", clock.elapsed());
        QCOMPARE(fixture.panel.review().files.size(), kFiles);
        const int total = fixture.panel.unseenCount();
        QCOMPARE(total, 80 + 120 * 2);
        for (int i = 0; i < total; ++i) {
            QCOMPARE(fixture.panel.unseenCount(), total - i);
            fixture.press(Qt::Key_M);
            QTest::qWait(1);
        }
        pulse.stop();
        // 每一處都要執行一次 Git；很多測試同時跑時會慢上好幾倍 / Each change runs Git once, which takes several times as long with many tests at once.
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.review().files.isEmpty() && !fixture.panel.isLoading(), kManyChangesMs);
        qInfo("%d changes in %lld ms, longest pause %lld ms", total, clock.elapsed(), longest);
        QVERIFY(longest < 150);
        QVERIFY(je::readReview(open(repo), {}).reviewed.has_value());
    }

    /// 按得比畫面快：上一個檔案晚到的結果不能移動新檔案裡的位置
    /// Keys faster than the screen: a late result of the last file must not move the place in the new one.
    void keysMayBeFasterThanTheScreen() {
        TestRepo repo;
        repo.init();
        repo.git({"commit", "-am", "clean"});
        constexpr int kFiles = 30;
        const auto name = [](int i) { return QStringLiteral("file%1.txt").arg(i, 3, 10, QLatin1Char('0')); };
        const auto lines = [](int i) { return numbered(400, QByteArray::number(i) + " "); };
        for (int i = 0; i < kFiles; ++i) {
            repo.write(name(i), lines(i));
        }
        repo.git({"add", "-A"});
        repo.git({"commit", "-m", "files"});
        // 一處、三處輪流：從只有一處的檔案走到有三處的，再走回來 / One change and three in turn, to walk from the shorter to the longer and back.
        for (int i = 0; i < kFiles; ++i) {
            QByteArray text = lines(i);
            for (const char* line : {" 10\n", " 200\n", " 390\n"}) {
                if (i % 2 == 1 || QByteArray(line) == " 10\n") {
                    text.replace(QByteArray::number(i) + line, "changed here\n");
                }
            }
            repo.write(name(i), text);
        }
        for (const int pace : {0, 1, 3}) {
            QTemporaryDir store;
            PanelFixture fixture(store.path(), repo.dir.path());
            QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
            QTRY_VERIFY_WITH_TIMEOUT(!shown.isEmpty(), 20000);
            const int total = fixture.panel.unseenCount();
            QCOMPARE(total, kFiles / 2 * 4);
            for (int i = 0; i < total; ++i) {
                QCOMPARE(fixture.panel.unseenCount(), total - i);
                fixture.press(Qt::Key_M);
                for (int round = 0; round < pace; ++round) {
                    QTest::qSleep(1);
                    QCoreApplication::processEvents();
                }
            }
            QCOMPARE(fixture.panel.unseenCount(), 0);
            QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.review().files.isEmpty() && !fixture.panel.isLoading(), kManyChangesMs);
        }
    }

    void keysMoveRevertUndoAndOpen() {
        TestRepo repo;
        repo.init();
        PanelFixture fixture(store_.path(), repo.dir.path());
        QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
        QTRY_VERIFY(!shown.isEmpty());
        const QByteArray changed = read(repo.dir.filePath("example.txt"));
        QCOMPARE(fixture.panel.currentFile(), 0);
        QCOMPARE(fixture.panel.currentHunk(), 0);
        fixture.press(Qt::Key_N);
        QCOMPARE(fixture.panel.currentHunk(), 1);
        fixture.press(Qt::Key_Return);
        QCOMPARE(fixture.opened, QStringList{"example.txt:10"});
        fixture.unsaved.insert("example.txt");
        fixture.press(Qt::Key_R);
        QCOMPARE(fixture.messages.size(), 1);
        QCOMPARE(read(repo.dir.filePath("example.txt")), changed);
        fixture.unsaved.clear();
        fixture.press(Qt::Key_R);
        QTRY_COMPARE(fixture.messages.size(), 2);
        QCOMPARE(read(repo.dir.filePath("example.txt")), QByteArray("ONE\nextra\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\n"));
        QTRY_COMPARE(fixture.panel.review().files.at(0).hunks.size(), 1);
        fixture.press(Qt::Key_U);
        QTRY_COMPARE(read(repo.dir.filePath("example.txt")), changed);
        QTRY_COMPARE(fixture.panel.review().files.at(0).hunks.size(), 2);
        fixture.press(Qt::Key_J);
        QCOMPARE(fixture.panel.currentFile(), 1);
        fixture.press(Qt::Key_K);
        QCOMPARE(fixture.panel.currentFile(), 0);
    }

    void hintsLeadToTheirPlace() {
        TestRepo repo;
        repo.init();
        repo.write("example.txt", "one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\n");
        repo.write("other.txt", "other\n");
        QVERIFY(QDir(repo.dir.path()).mkdir("tests"));
        repo.write("requirements.txt", "a\n");
        repo.write("tests/test_a.py", "x = 1\n\n\ndef test_one():\n    pass\n\n\ndef test_two():\n    pass\n");
        repo.git({"add", "."});
        repo.git({"commit", "-m", "tests"});
        repo.write("requirements.txt", "a\nb\n");
        repo.write("tests/test_a.py", "x = 2\ny = missing\n\n\ndef test_two():\n    pass\n");
        PanelFixture fixture(store_.path(), repo.dir.path());
        fixture.problems.append(je::Diagnostic{{{1, 4}, {1, 11}}, je::DiagnosticSeverity::Error, QStringLiteral("Undefined name `missing`"), {}, {}, -1});
        fixture.marks.insert("tests/test_a.py", {je::CoverageMark::Covered, je::CoverageMark::Missing});
        const auto* hints = fixture.panel.findChild<QListWidget*>("reviewHints");
        QTRY_COMPARE(fixture.panel.review().files.size(), 2);
        QTRY_VERIFY(hints->count() > 0);
        QCOMPARE(hints->count(), 1);
        QCOMPARE(hints->item(0)->text(), QString("Line 2: Changes which packages are installed."));
        QVERIFY(qobject_cast<QListView*>(fixture.panel.focusProxy())->model()->index(0, 0).data(Qt::ToolTipRole).toString().contains("packages"));
        fixture.press(Qt::Key_H);
        QCOMPARE(hints->currentRow(), 0);
        // 這個檔案沒有更多提示，到下一個有提示的檔案的第一則 / No more hints here, so on to the first one of the next file that has any.
        fixture.press(Qt::Key_H);
        QTRY_COMPARE(fixture.panel.currentFile(), 1);
        QTRY_COMPARE(hints->count(), 3);
        QCOMPARE(hints->findItems("Line 2: ", Qt::MatchStartsWith).size(), 3);
        QCOMPARE(hints->findItems("The test test_one was removed", Qt::MatchContains).size(), 1);
        auto* diff = static_cast<je::DiffView*>(fixture.panel.findChild<QWidget*>("reviewDiff"));
        fixture.press(Qt::Key_H);
        QTRY_COMPARE(diff->rightLineAtCursor(), 1);
        while (hints->currentRow() < 2) {
            fixture.press(Qt::Key_H);
        }
        QVERIFY(hints->hasFocus() || diff->rightEditor()->hasFocus() || !fixture.panel.isActiveWindow());
    }

    void jumpsToSuppressedDiagnostics() {
        TestRepo repo;
        repo.init();
        repo.write("example.py", "import os\nvalue = 1\n");
        repo.git({"add", "."});
        repo.git({"commit", "-m", "example"});
        repo.write("example.py", "import os  # noqa: F401\nvalue = 1\nother = value.name  # type: ignore\n");
        PanelFixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), 20000);
        const auto* hints = fixture.panel.findChild<QListWidget*>("reviewHints");
        QCOMPARE(hints->count(), 2);
        QCOMPARE(hints->item(0)->text(), QStringLiteral("Line 1: Suppresses diagnostics: # noqa: F401"));
        QCOMPARE(hints->item(1)->text(), QStringLiteral("Line 3: Suppresses diagnostics: # type: ignore"));
        auto* diff = static_cast<je::DiffView*>(fixture.panel.findChild<QWidget*>("reviewDiff"));
        QVERIFY(diff);
        fixture.press(Qt::Key_H);
        QCOMPARE(diff->rightLineAtCursor(), 0);
        fixture.press(Qt::Key_H);
        QCOMPARE(diff->rightLineAtCursor(), 2);
        fixture.press(Qt::Key_H, Qt::ShiftModifier);
        QCOMPARE(diff->rightLineAtCursor(), 0);
        fixture.press(Qt::Key_H, Qt::ShiftModifier);
        QCOMPARE(diff->rightLineAtCursor(), 2);
        fixture.press(Qt::Key_H);
        QCOMPARE(diff->rightLineAtCursor(), 0);
    }

    void jumpsToTestsThatMightNotRun() {
        TestRepo repo;
        repo.init();
        repo.write("test_order.py", "import pytest\n\ndef test_refund():\n    assert currency() == 'TWD'\n");
        repo.git({"add", "."});
        repo.git({"commit", "-m", "refund"});
        repo.write("test_order.py", "import pytest\npytest.importorskip('db')\n\ndef test_refund():\n    assert currency() == 'TWD'\n\ntest_refund.__test__ = False\n");
        PanelFixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), 20000);
        const auto* hints = fixture.panel.findChild<QListWidget*>("reviewHints");
        QVERIFY(hints);
        QCOMPARE(hints->count(), 2);
        QVERIFY(hints->item(0)->text().startsWith("Line 2: Skips tests if an import fails"));
        QVERIFY(hints->item(1)->text().startsWith("Line 7: May exclude tests from pytest collection"));
        auto* diff = static_cast<je::DiffView*>(fixture.panel.findChild<QWidget*>("reviewDiff"));
        QVERIFY(diff);
        fixture.press(Qt::Key_H);
        QCOMPARE(diff->rightLineAtCursor(), 1);
        fixture.press(Qt::Key_H);
        QCOMPARE(diff->rightLineAtCursor(), 6);
    }

    void walksHintsInBothDirections() {
        TestRepo repo;
        repo.init();
        repo.write("a.py", "one = 1\n");
        repo.write("b.py", "two = 2\n");
        repo.write("c.py", "three = 3\n");
        repo.git({"add", "."});
        repo.git({"commit", "-m", "three files"});
        repo.write("a.py", "one = 1  # noqa\n");
        repo.write("b.py", "two = 20\n");
        repo.write("c.py", "three = 3  # noqa\nmore = 4\nlast = 5  # type: ignore\n");
        PanelFixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), 20000);
        const auto* hints = fixture.panel.findChild<QListWidget*>("reviewHints");
        QVERIFY(hints);
        QCOMPARE(fixture.panel.currentFile(), 0);
        fixture.press(Qt::Key_H, Qt::ShiftModifier);
        QCOMPARE(hints->currentRow(), 0);
        QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
        fixture.press(Qt::Key_H, Qt::ShiftModifier);
        QTRY_COMPARE(shown.count(), 1);
        QCOMPARE(fixture.panel.currentFile(), 2);
        QCOMPARE(hints->currentRow(), 1);
        fixture.press(Qt::Key_Return);
        QCOMPARE(fixture.opened.last(), QString("c.py:2"));
        fixture.press(Qt::Key_H, Qt::ShiftModifier);
        QCOMPARE(hints->currentRow(), 0);
        fixture.press(Qt::Key_H, Qt::ShiftModifier);
        QTRY_COMPARE(shown.count(), 2);
        QCOMPARE(fixture.panel.currentFile(), 0);
        QCOMPARE(hints->currentRow(), 0);
        fixture.press(Qt::Key_H);
        QTRY_COMPARE(shown.count(), 3);
        QCOMPARE(fixture.panel.currentFile(), 2);
        QCOMPARE(hints->currentRow(), 0);
    }

    void hintSelectionBelongsToOneFile_data() {
        QTest::addColumn<QByteArray>("second");
        QTest::newRow("same hints") << QByteArray("b = 1  # noqa\nextra = b\nlast = extra * 3  # noqa\n");
        QTest::newRow("same first hint") << QByteArray("b = 1  # noqa\nextra = b\nlast = extra * 3  # type: ignore\n");
    }

    void hintSelectionBelongsToOneFile() {
        QFETCH(QByteArray, second);
        TestRepo repo;
        repo.init();
        repo.write("a.py", "a = 1\nextra = a\nlast = extra * 3\n");
        repo.write("b.py", "b = 1\nextra = b\nlast = extra * 3\n");
        repo.git({"add", "."});
        repo.git({"commit", "-m", "two modules"});
        repo.write("a.py", "a = 1  # noqa\nextra = a\nlast = extra * 3  # noqa\n");
        repo.write("b.py", second);
        PanelFixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), 20000);
        const auto* hints = fixture.panel.findChild<QListWidget*>("reviewHints");
        QVERIFY(hints);
        fixture.press(Qt::Key_H);
        QCOMPARE(hints->currentRow(), 0);
        QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
        fixture.press(Qt::Key_J);
        QTRY_COMPARE(shown.count(), 1);
        QCOMPARE(fixture.panel.currentFile(), 1);
        QCOMPARE(hints->currentRow(), -1);
        fixture.press(Qt::Key_H);
        QCOMPARE(hints->currentRow(), 0);
        fixture.press(Qt::Key_H);
        QCOMPARE(hints->currentRow(), 1);
        fixture.marks.insert("b.py", {je::CoverageMark::Missing, je::CoverageMark::None, je::CoverageMark::Covered});
        fixture.panel.coverageChanged();
        QCOMPARE(hints->count(), 3);
        QCOMPARE(hints->currentRow(), 2);
        fixture.press(Qt::Key_K);
        QTRY_COMPARE(shown.count(), 2);
        QCOMPARE(fixture.panel.currentFile(), 0);
        QCOMPARE(hints->currentRow(), -1);
        fixture.press(Qt::Key_H, Qt::ShiftModifier);
        QCOMPARE(hints->currentRow(), 1);
    }

    void changingFilesCancelsAPendingHint() {
        TestRepo repo;
        repo.init();
        repo.write("b.py", "two = 2\n");
        repo.write("c.py", "three = 3\n");
        repo.git({"add", "."});
        repo.git({"commit", "-m", "before"});
        repo.write("a.py", "one = 1\n");
        repo.write("b.py", "two = 2  # noqa\n");
        repo.write("c.py", "three = 3\nmore = 4  # type: ignore\n");
        PanelFixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), 20000);
        QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
        fixture.press(Qt::Key_H);
        QCOMPARE(fixture.panel.currentFile(), 1);
        fixture.press(Qt::Key_J);
        QCOMPARE(fixture.panel.currentFile(), 2);
        QTRY_COMPARE(shown.count(), 1);
        const auto* hints = fixture.panel.findChild<QListWidget*>("reviewHints");
        QVERIFY(hints);
        QCOMPARE(hints->count(), 1);
        QCOMPARE(hints->currentRow(), -1);
    }

    void aFileThatWasNotCheckedSaysSo() {
        TestRepo repo;
        repo.init();
        PanelFixture fixture(store_.path(), repo.dir.path());
        fixture.checked = false;
        const auto* note = fixture.panel.findChild<QLabel*>("reviewHintNote");
        QTRY_VERIFY(note->text().contains("could not be checked"));
        QVERIFY(note->isVisible() && !fixture.panel.findChild<QListWidget*>("reviewHints")->isVisible());
        fixture.press(Qt::Key_H);
        QVERIFY(fixture.messages.last().contains("There are no hints"));
        const auto before = fixture.messages.size();
        fixture.press(Qt::Key_H, Qt::ShiftModifier);
        QCOMPARE(fixture.messages.size(), before + 1);
        QVERIFY(fixture.messages.last().contains("There are no hints"));
        const auto buttons = fixture.panel.findChildren<QToolButton*>();
        QVERIFY(std::any_of(buttons.cbegin(), buttons.cend(), [](const QToolButton* button) {
            return button->accessibleName() == "Next Hint" && button->toolTip().contains("Previous Hint") &&
                   button->accessibleDescription().contains(QKeySequence(Qt::SHIFT | Qt::Key_H).toString(QKeySequence::NativeText));
        }));
    }

    void commentsFindTheirLineAgain() {
        je::ReviewComment comment;
        comment.path = "a.py";
        comment.line = 2;
        comment.code = "x = 1";
        QCOMPARE(je::locateComment(comment, {"a", "x = 1", "b"}), std::optional(2));
        QCOMPARE(je::locateComment(comment, {"x = 1", "new", "new", "x = 1", "b"}), std::optional(1));
        QVERIFY(!je::locateComment(comment, {"a", "x = 2"}).has_value());
        comment.deletedLine = true;
        QCOMPARE(je::locateComment(comment, {"a"}), std::optional(1));
        comment.id = 4;
        comment.text = "why\nthis";
        QCOMPARE(je::readReviewComments(je::serializeReviewComments({comment})), QList{comment});
        QVERIFY(je::reviewCommentsText({comment}).contains("#4 a.py:2\n- x = 1\nwhy\nthis\n"));
        QVERIFY(je::readReviewComments("[{\"id\":0}, 5]").isEmpty());
    }

    void finishingKeepsRepliesThatArriveDuringTheWrite() {
        TestRepo repo;
        repo.init();
        const auto store = open(repo);
        PanelFixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), 20000);
        for (int line = 1; line <= 4; ++line) {
            fixture.comments.add({.path = "example.txt", .line = line, .text = QString::number(line)});
        }
        QTRY_COMPARE(fixture.comments.comments().size(), 4);
        fixture.comments.setHandled(1, true, "Already reviewed");
        fixture.comments.setHandled(3, true, "Original reply");
        fixture.comments.setHandled(4, true, "Reopen this");
        auto gate = std::make_shared<QSemaphore>();
        fixture.queue.run(nullptr, [gate](const je::CheckpointStore&, const QString&) { (void)gate->tryAcquire(1, 20000); });
        fixture.panel.finish();
        fixture.comments.setHandled(2, true, "Arrived later");
        fixture.comments.setHandled(3, true, "Corrected reply");
        fixture.comments.setHandled(4, false);
        gate->release();
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.messages.isEmpty() && !fixture.panel.isLoading(), 20000);
        const auto saved = je::readReviewComments(read(store.folder + "/comments.json"));
        QCOMPARE(saved, fixture.comments.comments());
        QCOMPARE(saved.size(), 3);
        QCOMPARE(saved[0].id, 2);
        QCOMPARE(saved[0].note, QString("Arrived later"));
        QCOMPARE(saved[1].id, 3);
        QCOMPARE(saved[1].note, QString("Corrected reply"));
        QCOMPARE(saved[2].id, 4);
        QVERIFY(!saved[2].handled);
    }

    void repeatedFinishQueuesOneCompletedReview() {
        TestRepo repo;
        repo.init();
        const auto store = open(repo);
        PanelFixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), 20000);
        auto gate = std::make_shared<QSemaphore>();
        fixture.queue.run(nullptr, [gate](const je::CheckpointStore&, const QString&) { (void)gate->tryAcquire(1, 20000); });
        fixture.panel.finish();
        fixture.press(Qt::Key_M);
        fixture.panel.finish();
        auto refresh = std::make_shared<QSemaphore>();
        fixture.queue.run(nullptr, [refresh](const je::CheckpointStore&, const QString&) { (void)refresh->tryAcquire(1, 20000); });
        gate->release();
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.messages.isEmpty(), 20000);
        // 寫完但畫面還沒有換掉 / The write has finished but the old comparison is still on screen.
        fixture.panel.finish();
        fixture.press(Qt::Key_M);
        refresh->release();
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.review().files.isEmpty() && !fixture.panel.isLoading(), 20000);
        QCOMPARE(je::checkpoints(store).size(), 1);
        QCOMPARE(fixture.messages.size(), 1);
        QVERIFY(je::readReview(store, {}).seen.isEmpty());
    }

    void unfinishedCommentsStayWithTheirProject() {
        TestRepo a;
        TestRepo b;
        a.init();
        b.init();
        PanelFixture fixture(store_.path(), a.dir.path());
        auto* edit = fixture.panel.findChild<QPlainTextEdit*>("reviewCommentEdit");
        QVERIFY(edit);
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), 20000);
        fixture.press(Qt::Key_C);
        QVERIFY(edit->isVisible());
        const QString firstTree = fixture.panel.review().to;
        edit->setPlainText("Review in project A\n核對金額");
        auto cursor = edit->textCursor();
        cursor.setPosition(3);
        cursor.setPosition(7, QTextCursor::KeepAnchor);
        edit->setTextCursor(cursor);

        fixture.openProject(b);
        QVERIFY(!edit->isVisible());
        QVERIFY(edit->toPlainText().isEmpty());
        QVERIFY(!edit->document()->isUndoAvailable());
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.panel.isLoading() && fixture.panel.currentFile() >= 0, 20000);
        fixture.press(Qt::Key_C);
        QVERIFY(edit->isVisible() && edit->toPlainText().isEmpty());
        edit->setPlainText("Different comment B");
        a.write("example.txt", "Later version in project A\n");
        fixture.openProject(a);
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.panel.isLoading() && fixture.panel.currentFile() >= 0, 20000);
        QVERIFY(fixture.panel.review().to != firstTree);
        QVERIFY(edit->isVisible());
        QCOMPARE(edit->toPlainText(), QString("Review in project A\n核對金額"));
        QCOMPARE(edit->textCursor().anchor(), 3);
        QCOMPARE(edit->textCursor().position(), 7);
        QTest::keyClick(edit, Qt::Key_Return, Qt::ControlModifier);
        QTRY_COMPARE(fixture.comments.openCount(), 1);
        QCOMPARE(fixture.comments.comments().first().tree, firstTree);
        fixture.openProject(b);
        QCOMPARE(edit->toPlainText(), QString("Different comment B"));
        QTest::keyClick(edit, Qt::Key_Escape);
        fixture.openProject(a);
        QVERIFY(!edit->isVisible() && edit->toPlainText().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(fixture.comments.openCount(), 1, 20000);
        QCOMPARE(fixture.comments.comments().first().tree, firstTree);
        fixture.openProject(b);
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.panel.isLoading(), 20000);
        QVERIFY(!edit->isVisible() && edit->toPlainText().isEmpty());
        QVERIFY(fixture.comments.comments().isEmpty());
    }

    void pendingReviewSurvivesProjectSwitch_data() {
        QTest::addColumn<QString>("action");
        for (const char* action : {"mark", "finish", "comment"}) {
            QTest::newRow(action) << QString::fromLatin1(action);
        }
    }

    void pendingReviewSurvivesProjectSwitch() {
        QFETCH(QString, action);
        TestRepo repo;
        repo.init();
        const auto store = open(repo);
        QTemporaryDir next;
        PanelFixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), 20000);
        bool loaded = false;
        fixture.comments.whenLoaded(this, [&loaded] { loaded = true; });
        QTRY_VERIFY(loaded);
        const QString tree = fixture.panel.review().to;

        // 暫停工作執行緒，保證使用者換了專案才輪到寫入 / Hold writes behind the switch without relying on Git timing.
        auto gate = std::make_shared<QSemaphore>();
        fixture.queue.run(nullptr, [gate](const je::CheckpointStore&, const QString&) { (void)gate->tryAcquire(1, 20000); });
        if (action == "mark") {
            fixture.press(Qt::Key_M);
        } else if (action == "finish") {
            fixture.panel.finish();
        } else {
            je::ReviewComment comment;
            comment.path = "example.txt";
            comment.tree = tree;
            comment.text = "Please check the total";
            fixture.comments.add(comment);
            fixture.comments.setHandled(1, true, "Checked twice");
        }
        fixture.panel.hide();
        fixture.queue.setProject(next.path());
        fixture.comments.reset();
        fixture.panel.reset();
        gate->release();
        bool drained = false;
        fixture.queue.run(this, [](const je::CheckpointStore&, const QString&) {}, [&drained] { drained = true; });
        QTRY_VERIFY_WITH_TIMEOUT(drained, 20000);
        QVERIFY(fixture.messages.isEmpty());
        QVERIFY(fixture.comments.comments().isEmpty());
        checkSavedReview(action, store, tree);
    }

    void commentsAreWrittenSentAndFollowed() {
        TestRepo repo;
        repo.init();
        {
            PanelFixture fixture(store_.path(), repo.dir.path());
            QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
            QTRY_VERIFY(!shown.isEmpty());
            fixture.press(Qt::Key_N);
            fixture.press(Qt::Key_C);
            auto* edit = fixture.panel.findChild<QPlainTextEdit*>("reviewCommentEdit");
            QVERIFY(edit->hasFocus());
            // 單鍵操作在寫意見時只是文字 / While writing, the single keys are just text.
            QTest::keyClicks(edit, "Remove this jump");
            QCOMPARE(edit->toPlainText(), QString("Remove this jump"));
            QCOMPARE(fixture.panel.currentHunk(), 1);
            QTest::keyClick(edit, Qt::Key_Return, Qt::ControlModifier);
            QTRY_COMPARE(fixture.comments.openCount(), 1);
            const je::ReviewComment written = fixture.comments.comments().first();
            QCOMPARE(written.path, QString("example.txt"));
            QCOMPARE(written.line, 11);
            QCOMPARE(written.code, QString("TEN"));
            fixture.press(Qt::Key_T);
            QCOMPARE(fixture.sent.size(), 1);
            QVERIFY(fixture.sent.first().contains("#1 example.txt:11\n> TEN\nRemove this jump"));
        }
        // 重新開啟後意見還在；處理過的意見顯示寫了之後的修改 / Comments survive a restart, and a handled one shows what changed since.
        PanelFixture fixture(store_.path(), repo.dir.path());
        QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
        QTRY_COMPARE(fixture.comments.openCount(), 1);
        QTRY_VERIFY(!shown.isEmpty());
        repo.write("example.txt", "ONE\nextra\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten steps\n");
        fixture.comments.setHandled(1, true, "Removed it");
        QCOMPARE(fixture.comments.openCount(), 0);
        fixture.panel.showComment(1);
        QTRY_COMPARE(fixture.panel.review().request.base, je::ReviewBase::Point);
        QCOMPARE(fixture.panel.review().files.size(), 1);
        QCOMPARE(fixture.panel.review().files.first().hunks.size(), 1);
        QCOMPARE(fixture.panel.review().files.first().hunks.first().range.currentStart, 10);
        fixture.panel.finish();
        QTRY_VERIFY(fixture.comments.comments().isEmpty());
    }

    void commentsOfAPullRequestAppearAtTheirLines() {
        TestRepo repo;
        repo.init();
        PanelFixture fixture(store_.path(), repo.dir.path());
        QSignalSpy shown(&fixture.panel, &je::ReviewPanel::differenceShown);
        QTRY_VERIFY(!shown.isEmpty());
        je::ReviewComment comment;
        comment.path = "example.txt";
        // 寫下之後上面多了幾行 / Lines were added above it since it was written.
        comment.line = 9;
        comment.code = "TEN";
        comment.text = "octo: Why capitals?";
        comment.source = "https://github.com/o/r/pull/7#discussion_r1";
        fixture.comments.addFromPullRequest({comment});
        fixture.comments.addFromPullRequest({comment});
        QTRY_COMPARE(fixture.comments.openCount(), 1);
        const int id = fixture.comments.comments().first().id;
        fixture.panel.showComment(id);
        QTRY_VERIFY(fixture.panel.findChild<QPlainTextEdit*>("diffRight")->textCursor().block().text().endsWith("TEN"));
        fixture.press(Qt::Key_T);
        QVERIFY2(fixture.sent.value(0).contains("Other people wrote this text."), qPrintable(fixture.sent.value(0)));
        fixture.comments.remove(id);
    }

    void theFileBeingReadStaysUntilAsked() {
        TestRepo repo;
        repo.init();
        PanelFixture fixture(store_.path(), repo.dir.path());
        QTRY_COMPARE(fixture.panel.review().files.size(), 2);
        QTRY_VERIFY(fixture.panel.findChild<QWidget*>("reviewDiff") != nullptr);
        QPointer<QWidget> view = fixture.panel.findChild<QWidget*>("reviewDiff");
        fixture.press(Qt::Key_M);
        QCOMPARE(fixture.panel.unseenCount(), 2);
        // 別的檔案變了：清單更新，畫面不動 / Another file changed: the list follows and the view stays.
        repo.write("another.py", "x = 1\n");
        fixture.panel.filesChanged();
        QTRY_COMPARE(fixture.panel.review().files.size(), 3);
        QCOMPARE(fixture.panel.unseenCount(), 3);
        QVERIFY(!view.isNull() && view->isVisible());
        const int file = fixture.panel.currentFile();
        QCOMPARE(fixture.panel.review().files.at(file).change.path, QString("example.txt"));
        // 正在看的檔案變了：先提示，按 G 才換；沒變的那一處仍然是看過的
        // The file being read changed: only a notice until G is pressed, and the untouched change stays seen.
        repo.write("example.txt", "ONE\nextra\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nTEN AGAIN\n");
        fixture.panel.filesChanged();
        const auto notice = [&fixture] {
            for (const QLabel* label : fixture.panel.findChildren<QLabel*>()) {
                if (label->isVisible() && label->text().contains("Press G")) {
                    return true;
                }
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(notice(), 10000);
        QVERIFY(!view.isNull() && view->isVisible());
        fixture.press(Qt::Key_G);
        QTRY_VERIFY(view.isNull());
        QVERIFY(!notice());
        QCOMPARE(fixture.panel.unseenCount(), 3);
    }
};

QTEST_MAIN(TestReview)
#include "test_review.moc"
