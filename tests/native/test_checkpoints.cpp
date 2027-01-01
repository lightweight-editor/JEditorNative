// 檢查點：記下與比較整個專案，並證明使用者的倉庫一個位元組都沒有改變。
// Checkpoints: recording and comparing the whole project, and proof that not a byte of the user's repository changes.
#include "core/Checkpoints.h"
#include "core/SharedDirectory.h"

#include "GitFixture.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFuture>
#include <QSemaphore>
#include <QSignalSpy>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <algorithm>
#include <atomic>

namespace {

bool put(const QString& path, const QByteArray& text) {
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
}

/// .git 裡每個檔案的路徑與內容，物件以外還有時間：git 用到既有物件時會更新它的時間，免得被當成沒人用而清掉
/// Path and content of every file in .git, and its time except for objects: git touches an existing object that it uses,
/// so that it is not cleaned up as unused.
QByteArray fingerprint(const QString& folder) {
    QStringList files;
    QDirIterator entries(folder, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (entries.hasNext()) {
        files.append(entries.next());
    }
    files.sort();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const QString& name : std::as_const(files)) {
        QFile file(name);
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        hash.addData(name.toUtf8());
        if (!name.contains("/objects/")) {
            hash.addData(QByteArray::number(QFileInfo(name).lastModified().toMSecsSinceEpoch()));
        }
        hash.addData(file.readAll());
    }
    return hash.result();
}

std::optional<QByteArray> content(const je::CheckpointStore& store, const QByteArray& blob) {
    const auto contents = je::readBlobs(store, {blob}, 1024 * 1024);
    return contents.contains(blob) ? std::optional(contents.value(blob)) : std::nullopt;
}

const je::TreeChange* changeOf(const QList<je::TreeChange>& changes, const QString& path) {
    const auto found = std::find_if(changes.cbegin(), changes.cend(), [&path](const je::TreeChange& change) { return change.path == path; });
    return found == changes.cend() ? nullptr : &*found;
}

}  // namespace

class TestCheckpoints : public QObject {
    Q_OBJECT

    QTemporaryDir store_;

    je::CheckpointStore open(const TestRepo& repo) {
        QString error;
        const je::CheckpointStore store = je::openCheckpointStore(repo.context(), store_.path(), &error);
        if (!store.isValid()) {
            qWarning("%s", qPrintable(error));
        }
        return store;
    }

    QString snapshot(const je::CheckpointStore& store) {
        QString error;
        const QString tree = je::snapshotTree(store, &error);
        if (tree.isEmpty()) {
            qWarning("%s", qPrintable(error));
        }
        return tree;
    }

private slots:
    void batchedReadsSeparateMissingObjectsAndLimits() {
        TestRepo repo;
        repo.init();
        auto store = open(repo);
        const auto tree = snapshot(store);
        const auto edits = je::compareTrees(store, je::headTree(store), tree, nullptr);
        const auto* small = changeOf(edits, "other.txt");
        const auto* large = changeOf(edits, "example.txt");
        QVERIFY(small && large);
        const QByteArray missing(small->newBlob.size(), '0');
        const QList<QByteArray> names{tree.toLatin1(), small->newBlob, large->newBlob, missing, small->newBlob, {}};
        const QByteArray saved = "changed\n";
        const auto contents = je::readBlobs(store, names, saved.size());
        QCOMPARE(contents.size(), 1);
        QCOMPARE(contents.value(small->newBlob), saved);
        const auto withTree = je::readBlobs(store, {tree.toLatin1(), small->newBlob}, 4096);
        QCOMPARE(withTree.size(), 1);
        QCOMPARE(withTree.value(small->newBlob), saved);
        QSet<QByteArray> oversized;
        const auto limited = je::readBlobs(store, names, saved.size(), &oversized);
        QCOMPARE(limited, contents);
        QCOMPARE(oversized, QSet<QByteArray>{large->newBlob});
        store.git.cancelled = std::make_shared<std::atomic_bool>(true);
        QVERIFY(je::readBlobs(store, names, saved.size(), &oversized).isEmpty());
        QVERIFY(oversized.isEmpty());
    }

    void theUsersRepositoryNeverChanges() {
        TestRepo repo;
        repo.init();
        repo.git({"add", "other.txt"});
        repo.write(".gitignore", "secret.txt\n");
        repo.write("secret.txt", "password\n");
        repo.write("brand new.py", "x = 1\n");
        const QByteArray before = fingerprint(repo.dir.filePath(".git"));
        const je::CheckpointStore store = open(repo);
        const QString first = snapshot(store);
        QVERIFY(!first.isEmpty());
        QVERIFY(je::recordCheckpoint(store, first, je::Checkpoint::Kind::Automatic));
        repo.write("brand new.py", "x = 2\ny = 3\n");
        QVERIFY(QFile::remove(repo.dir.filePath("other.txt")));
        const QString second = snapshot(store);
        const QList<je::TreeChange> changes = je::compareTrees(store, first, second, nullptr);
        QCOMPARE(changes.size(), 2);
        const auto* edited = changeOf(changes, "brand new.py");
        QVERIFY(edited != nullptr);
        QCOMPARE(edited->kind, je::TreeChange::Kind::Modified);
        QCOMPARE(edited->added, 2);
        QCOMPARE(edited->removed, 1);
        QCOMPARE(content(store, edited->oldBlob), std::optional<QByteArray>("x = 1\n"));
        QCOMPARE(content(store, edited->newBlob), std::optional<QByteArray>("x = 2\ny = 3\n"));
        const auto* removed = changeOf(changes, "other.txt");
        QVERIFY(removed != nullptr);
        QCOMPARE(removed->kind, je::TreeChange::Kind::Deleted);
        je::pruneCheckpoints(store, 5, 1024 * 1024);
        QCOMPARE(fingerprint(repo.dir.filePath(".git")), before);
        // 忽略的檔案不會被記下 / Ignored files are not recorded.
        QVERIFY(changeOf(je::compareTrees(store, je::headTree(store), second, nullptr), "secret.txt") == nullptr);
    }

    void headAndForkPointAreAvailableAsBases() {
        TestRepo repo;
        repo.init();
        repo.git({"commit", "-am", "second"});
        repo.git({"checkout", "-b", "feature"});
        repo.write("feature.py", "a = 1\n");
        repo.git({"add", "."});
        repo.git({"commit", "-m", "feature"});
        repo.write("feature.py", "a = 2\n");
        const je::CheckpointStore store = open(repo);
        const QString now = snapshot(store);
        const auto fromHead = je::compareTrees(store, je::headTree(store), now, nullptr);
        QCOMPARE(fromHead.size(), 1);
        QCOMPARE(fromHead.first().kind, je::TreeChange::Kind::Modified);
        const auto fork = je::forkPoint(store);
        QVERIFY(fork.has_value());
        QCOMPARE(fork->branch, QString("main"));
        const auto fromFork = je::compareTrees(store, fork->tree, now, nullptr);
        QCOMPARE(fromFork.size(), 1);
        QCOMPARE(fromFork.first().kind, je::TreeChange::Kind::Added);
        repo.git({"stash"});
        repo.git({"checkout", "main"});
        QVERIFY(!je::forkPoint(store).has_value());
    }

    void renamesBinariesLineEndingsAndConflicts() {
        TestRepo repo;
        repo.init();
        repo.git({"config", "core.autocrlf", "true"});
        repo.git({"checkout", "--", "."});
        const je::CheckpointStore store = open(repo);
        const QString clean = snapshot(store);
        // 換行轉換不算修改 / Line-ending conversion is no change.
        QCOMPARE(clean, je::headTree(store));
        QVERIFY(QFile::rename(repo.dir.filePath("example.txt"), repo.dir.filePath("moved.txt")));
        repo.write("image.bin", QByteArray("\0\1\2\3", 4));
        auto changes = je::compareTrees(store, clean, snapshot(store), nullptr);
        QCOMPARE(changes.size(), 2);
        QCOMPARE(changeOf(changes, "moved.txt")->kind, je::TreeChange::Kind::Renamed);
        QCOMPARE(changeOf(changes, "moved.txt")->oldPath, QString("example.txt"));
        QVERIFY(changeOf(changes, "image.bin")->binary);

        repo.git({"add", "-A"});
        repo.git({"commit", "-m", "moved"});
        repo.git({"checkout", "-b", "side"});
        repo.write("moved.txt", "side\n");
        repo.git({"commit", "-am", "side"});
        repo.git({"checkout", "main"});
        repo.write("moved.txt", "main\n");
        repo.git({"commit", "-am", "main"});
        QProcess merge;
        merge.setWorkingDirectory(repo.dir.path());
        merge.start("git", {"merge", "side"});
        QVERIFY(merge.waitForFinished());
        QVERIFY(merge.exitCode() != 0);
        const QByteArray before = fingerprint(repo.dir.filePath(".git"));
        changes = je::compareTrees(store, je::headTree(store), snapshot(store), nullptr);
        QCOMPARE(changes.size(), 1);
        QVERIFY(content(store, changes.first().newBlob)->contains("<<<<<<<"));
        QCOMPARE(fingerprint(repo.dir.filePath(".git")), before);
    }

    void submodulesFiltersAndHugeFiles() {
        TestRepo inner;
        inner.init();
        TestRepo repo;
        repo.init();
        repo.git({"-c", "protocol.file.allow=always", "submodule", "add", inner.dir.path(), "lib"});
        repo.write(".gitattributes", "*.dat filter=upper\n");
        repo.git({"config", "filter.upper.clean", "tr a-z A-Z"});
        repo.git({"config", "filter.upper.required", "false"});
        repo.write("a.dat", "abc\n");
        repo.git({"add", "-A"});
        repo.git({"commit", "-m", "submodule"});
        const je::CheckpointStore store = open(repo);
        const QString clean = snapshot(store);
        QCOMPARE(clean, je::headTree(store));
        // 子模組裡沒提交的修改不算；沒加入的內嵌倉庫與很大的新檔案略過
        // Uncommitted edits inside a submodule do not count; embedded repositories and huge new files are skipped.
        QVERIFY(put(repo.dir.filePath("lib/other.txt"), "edited inside\n"));
        TestRepo nested;
        QVERIFY(QDir().mkpath(repo.dir.filePath("nested")));
        QProcess init;
        init.setWorkingDirectory(repo.dir.filePath("nested"));
        init.start("git", {"init"});
        QVERIFY(init.waitForFinished());
        QVERIFY(put(repo.dir.filePath("nested/x.py"), "x = 1\n"));
        QVERIFY(put(repo.dir.filePath("huge.log"), QByteArray(5 * 1024 * 1024, 'x')));
        QCOMPARE(snapshot(store), clean);
        repo.git({"-C", "lib", "-c", "user.name=t", "-c", "user.email=t@example.invalid", "commit", "-am", "inside"});
        const auto changes = je::compareTrees(store, clean, snapshot(store), nullptr);
        QCOMPARE(changes.size(), 1);
        QVERIFY(changes.first().isSubmodule());
    }

    void largeFileStorageStaysOutOfTheRepository() {
        TestRepo repo;
        repo.init();
        QProcess lfs;
        lfs.setWorkingDirectory(repo.dir.path());
        lfs.start("git", {"lfs", "install", "--local"});
        if (!lfs.waitForFinished() || lfs.exitCode() != 0) {
            QSKIP("git-lfs is not installed");
        }
        repo.write(".gitattributes", "*.bin filter=lfs diff=lfs merge=lfs -text\n");
        repo.write("model.bin", "first\n");
        repo.git({"add", "-A"});
        repo.git({"commit", "-m", "lfs"});
        repo.write("model.bin", "second version\n");
        repo.write("new.bin", "third\n");
        const QByteArray before = fingerprint(repo.dir.filePath(".git"));
        const je::CheckpointStore store = open(repo);
        const auto changes = je::compareTrees(store, je::headTree(store), snapshot(store), nullptr);
        QCOMPARE(changes.size(), 2);
        QVERIFY(content(store, changeOf(changes, "model.bin")->newBlob)->startsWith("version https://git-lfs"));
        QCOMPARE(je::hashWorkingFile(store, "model.bin"), changeOf(changes, "model.bin")->newBlob);
        QCOMPARE(fingerprint(repo.dir.filePath(".git")), before);
    }

    void hooksDoNotRunAndSubfoldersUseTheWholeRepository() {
        TestRepo repo;
        repo.init();
        QVERIFY(put(repo.dir.filePath(".git/hooks/post-index-change"), "#!/bin/sh\necho ran > hook-ran.txt\n"));
        QFile(repo.dir.filePath(".git/hooks/post-index-change")).setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QVERIFY(put(repo.dir.filePath("inner/a.py"), "a = 1\n"));
        je::GitContext context = repo.context();
        context.root = repo.dir.filePath("inner");
        const je::CheckpointStore store = je::openCheckpointStore(context, store_.path(), nullptr);
        QCOMPARE(store.git.root, repo.dir.path());
        QCOMPARE(je::compareTrees(store, je::headTree(store), snapshot(store), nullptr).size(), 3);
        QVERIFY(!QFileInfo::exists(repo.dir.filePath("hook-ran.txt")));
        // 寫回工作目錄的內容會套用換行設定 / Content for the working folder follows the line-ending settings.
        repo.git({"config", "core.autocrlf", "true"});
        const QByteArray blob = je::hashWorkingFile(store, "inner/a.py");
        snapshot(store);
        QCOMPARE(je::readWorkingContent(store, blob, "inner/a.py"), std::optional<QByteArray>("a = 1\r\n"));
    }

    void worktreesAndUnbornBranches() {
        TestRepo repo;
        repo.init();
        const QString linked = repo.dir.path() + "-linked";
        repo.git({"worktree", "add", "-b", "other", linked});
        je::GitContext context = repo.context();
        context.root = linked;
        context.gitDir.clear();
        const je::CheckpointStore store = je::openCheckpointStore(context, store_.path(), nullptr);
        QVERIFY(store.isValid());
        QVERIFY(put(linked + "/only-here.py", "x = 1\n"));
        const auto changes = je::compareTrees(store, je::headTree(store), snapshot(store), nullptr);
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.first().path, QString("only-here.py"));
        repo.git({"worktree", "remove", "--force", linked});

        TestRepo fresh;
        fresh.git({"init", "-b", "main"});
        fresh.write("first.py", "x = 1\n");
        const je::CheckpointStore unborn = open(fresh);
        const auto added = je::compareTrees(unborn, je::headTree(unborn), snapshot(unborn), nullptr);
        QCOMPARE(added.size(), 1);
        QCOMPARE(added.first().kind, je::TreeChange::Kind::Added);
    }

    void concurrentDirectoryCreationLeavesEveryCallerReady() {
        QTemporaryDir settings;
        QVERIFY(settings.isValid());
        constexpr int kClients = 8;
        constexpr int kRounds = 16;
        QThreadPool pool;
        pool.setMaxThreadCount(kClients);
        std::atomic_int failures = 0;
        for (int round = 0; round < kRounds; ++round) {
            const auto path = settings.filePath(QString("%1/cold/checkpoints/project/points").arg(round));
            QSemaphore ready, start;
            for (int i = 0; i < kClients; ++i) {
                pool.start([&] {
                    ready.release();
                    start.acquire();
                    if (!je::ensureSharedDirectory(path) || !QFileInfo(path).isDir()) ++failures;
                });
            }
            ready.acquire(kClients);
            start.release(kClients);
            pool.waitForDone();
        }
        QCOMPARE(failures.load(), 0);
    }

    void aFileCannotStandInForACheckpointFolder() {
        QTemporaryDir settings;
        QTemporaryDir project;
        QVERIFY(project.isValid() && settings.isValid());
        const auto blocker = settings.filePath("reserved");
        QVERIFY(put(blocker, "existing"));
        QVERIFY(!je::ensureSharedDirectory(blocker));
        QString error;
        const auto store = je::openCheckpointStore(je::checkpointContext(project.path()), blocker, &error);
        QVERIFY(!store.isValid() && !error.isEmpty());
        QFile original(blocker);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), QByteArray("existing"));
    }

    void concurrentFirstOpenOfPrivateRepository() {
        QTemporaryDir project;
        QTemporaryDir settings;
        QVERIFY(project.isValid() && settings.isValid());
        QVERIFY(put(project.filePath("code.py"), "x = 1\n"));
        const auto git = je::checkpointContext(project.path());
        constexpr int kClients = 4;
        QThreadPool pool;
        pool.setMaxThreadCount(kClients);
        QSemaphore ready, start;
        QList<QFuture<QString>> results;
        for (int i = 0; i < kClients; ++i) {
            results.append(QtConcurrent::run(&pool, [&, folder = settings.filePath("cold/checkpoints")] {
                ready.release();
                start.acquire();
                QString error;
                const auto store = je::openCheckpointStore(git, folder, &error);
                if (!store.isValid() || !store.isPrivate) return error.isEmpty() ? QString("No private repository") : error;
                if (!QFileInfo(store.folder + "/points").isDir()) return QString("Missing points folder");
                for (const auto* option : {"core.autocrlf", "core.longpaths"}) {
                    const auto result = je::runGitWorker(store.git, {"config", "--local", option});
                    if (!result.ok || result.data.trimmed() != (qstrcmp(option, "core.autocrlf") == 0 ? "false" : "true"))
                        return QString("Missing setting %1").arg(option);
                }
                return QString();
            }));
        }
        ready.acquire(kClients);
        start.release(kClients);
        pool.waitForDone();
        for (const auto& result : std::as_const(results)) {
            const auto error = result.result();
            QVERIFY2(error.isEmpty(), qPrintable(error));
        }
        QVERIFY(!QFileInfo::exists(project.filePath(".git")));
    }

    void aProjectWithoutGitWorksToo() {
        QTemporaryDir project;
        QVERIFY(put(project.filePath("a.py"), "a = 1\r\n") && put(project.filePath(".venv/lib.py"), "skip\n"));
        je::GitContext context{"git", project.path(), {}, QProcessEnvironment::systemEnvironment(), std::make_shared<std::atomic_bool>(false)};
        const je::CheckpointStore store = je::openCheckpointStore(context, store_.path(), nullptr);
        QVERIFY(store.isValid());
        const QString first = snapshot(store);
        QCOMPARE(je::compareTrees(store, je::headTree(store), first, nullptr).size(), 1);
        QVERIFY(put(project.filePath("a.py"), "a = 2\r\n") && put(project.filePath("b.py"), "b = 1\n"));
        const auto changes = je::compareTrees(store, first, snapshot(store), nullptr);
        QCOMPARE(changes.size(), 2);
        QCOMPARE(content(store, changeOf(changes, "a.py")->newBlob), std::optional<QByteArray>("a = 2\r\n"));
        QVERIFY(!QFileInfo::exists(project.filePath(".git")));
        QVERIFY(!je::forkPoint(store).has_value());
    }

    /// 檔案、索引和修改都在同一刻：只有內容看得出不同 / The file, the index and the change share one moment, so only the content tells.
    void aChangeInTheSameMomentIsNotMissed() {
        TestRepo repo;
        repo.init();
        const QDateTime moment = QDateTime::fromSecsSinceEpoch(QDateTime::currentSecsSinceEpoch() - 5);
        const auto stamp = [&](const QString& path) {
            QFile file(repo.dir.filePath(path));
            return file.open(QIODevice::ReadWrite) && file.setFileTime(moment, QFileDevice::FileModificationTime);
        };
        repo.write("same.py", "a = 1\n");
        QVERIFY(stamp("same.py"));
        repo.git({"add", "-A"});
        repo.git({"commit", "-m", "same"});
        QVERIFY(stamp(".git/index"));
        repo.write("same.py", "a = 2\n");
        QVERIFY(stamp("same.py"));
        const je::CheckpointStore store = open(repo);
        const auto changes = je::compareTrees(store, je::headTree(store), snapshot(store), nullptr);
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.first().path, QString("same.py"));
    }

    void oneContextWorksOnSeveralThreads() {
        TestRepo repo;
        repo.init();
        constexpr int kRounds = 10;
        constexpr int kThreads = 4;
        for (int round = 0; round < kRounds; ++round) {
            je::GitContext context = repo.context();
            context.environment.insert("JEDITOR_TEST_VALUE", QString::number(round));
            QList<QFuture<bool>> runs;
            for (int i = 0; i < kThreads; ++i) {
                runs.append(QtConcurrent::run([&context] { return je::runGitWorker(context, {"rev-parse", "HEAD"}).ok; }));
            }
            for (QFuture<bool>& run : runs) {
                QVERIFY(run.result());
            }
        }
    }

    void pointsAreListedAndCleaned() {
        TestRepo repo;
        repo.init();
        const je::CheckpointStore store = open(repo);
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QString first = snapshot(store);
        const auto reviewed = je::recordCheckpoint(store, first, je::Checkpoint::Kind::Reviewed, "看完了 all of it", now.addDays(-30));
        QVERIFY(reviewed.has_value());
        repo.write("example.txt", "old\n");
        const QString second = snapshot(store);
        QVERIFY(je::recordCheckpoint(store, second, je::Checkpoint::Kind::Automatic, {}, now.addDays(-10)));
        repo.write("example.txt", "new\n");
        const QString third = snapshot(store);
        QVERIFY(je::recordCheckpoint(store, third, je::Checkpoint::Kind::Automatic, {}, now));
        // 內容沒變時不重複記 / Nothing changed: nothing is recorded again.
        QCOMPARE(je::recordCheckpoint(store, third, je::Checkpoint::Kind::Automatic)->time.toMSecsSinceEpoch(), now.toMSecsSinceEpoch());
        QCOMPARE(je::checkpoints(store).size(), 3);
        QCOMPARE(je::checkpoints(store).last(), *reviewed);
        // 物件很新時不清；過一陣子後，過期檢查點的內容才消失 / Fresh objects stay; later the expired checkpoint's contents go.
        je::pruneCheckpoints(store, 5, 1024 * 1024, now.addSecs(7200));
        const QList<je::Checkpoint> left = je::checkpoints(store);
        QCOMPARE(left.size(), 2);
        QCOMPARE(left.last(), *reviewed);
        QVERIFY(!je::compareTrees(store, first, third, nullptr).isEmpty());
        QString error;
        QVERIFY(je::compareTrees(store, second, third, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        // 超過大小上限時丟掉較舊的，但看完的還在 / Above the size limit the older ones go, but the reviewed one stays.
        je::pruneCheckpoints(store, 5, 1, now.addSecs(7200));
        QVERIFY(je::checkpoints(store).contains(*reviewed));
    }

    // 換專案或關視窗會取消清理問到一半的 git，那時不能把還在用的內容當成沒人用
    // Switching the project or closing the window cancels git in the middle of cleaning. Contents in use must not pass for unused then.
    void cleaningThatIsCutShortRemovesNothing() {
        TestRepo repo;
        repo.init();
        repo.write("new.txt", "kept\n");
        const je::CheckpointStore store = open(repo);
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QString tree = snapshot(store);
        QVERIFY(je::recordCheckpoint(store, tree, je::Checkpoint::Kind::Reviewed, {}, now));
        const auto kept = [&] {
            const QList<je::TreeChange> changes = je::compareTrees(store, je::headTree(store), tree, nullptr);
            const auto* added = changeOf(changes, "new.txt");
            return added != nullptr && content(store, added->newBlob) == std::optional<QByteArray>("kept\n");
        };
        QVERIFY(kept());
        store.git.cancelled->store(true);
        je::pruneCheckpoints(store, 5, 1, now.addSecs(7200));
        store.git.cancelled->store(false);
        QVERIFY(kept());
        // 使用者的倉庫清掉了某棵樹，不會讓其他過期的內容永遠留著 / A tree that the user's repository dropped does not keep expired contents for ever.
        repo.write("new.txt", "expired\n");
        const QString old = snapshot(store);
        const QByteArray expired = changeOf(je::compareTrees(store, tree, old, nullptr), "new.txt")->newBlob;
        QVERIFY(content(store, expired).has_value());
        QVERIFY(je::recordCheckpoint(store, QString(40, u'1'), je::Checkpoint::Kind::Automatic, {}, now.addSecs(1)));
        je::pruneCheckpoints(store, 5, 1024 * 1024, now.addSecs(7200));
        QVERIFY(!content(store, expired).has_value());
        QVERIFY(kept());
    }

    // 標籤寫在檔名裡；還原時的標籤是檔案路徑，中文路徑很容易就太長
    // The label is part of a file name. For a revert it is the file's path, and a Chinese path easily gets too long.
    void longLabelsStillFitIntoAFileName() {
        TestRepo repo;
        repo.init();
        const je::CheckpointStore store = open(repo);
        const QString tree = snapshot(store);
        const QString faces = u'a' + QStringLiteral("\U0001F642").repeated(60);
        for (const QString& label : {QString(80, QChar(0x5B57)), faces, QString(200, u'x')}) {
            const auto point = je::recordCheckpoint(store, tree, je::Checkpoint::Kind::BeforeRevert, label);
            QVERIFY(point.has_value());
            QCOMPARE(je::checkpoints(store).first(), *point);
            QVERIFY(!point->label.isEmpty() && label.startsWith(point->label));
            QVERIFY(!point->label.back().isHighSurrogate());
        }
    }

    void handoffRequiresACompleteSnapshot() {
        TestRepo repo;
        repo.init();
        repo.write("notes.txt", "in progress\n");
        je::CheckpointQueue queue(store_.path());
        queue.setProject(repo.dir.path());
        QSignalSpy recorded(&queue, &je::CheckpointQueue::recorded);
        QList<std::optional<je::Checkpoint>> results;
        QStringList errors;
        const auto done = [&](const auto& point, const QString& error) {
            results.append(point);
            errors.append(error);
        };
        queue.takeHandoff(this, done);
        queue.takeHandoff(this, done);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 2, 20000);
        QVERIFY2(results[0] && results[1], qPrintable(errors.join("\n")));
        QCOMPARE(results[0]->kind, je::Checkpoint::Kind::Handoff);
        QCOMPARE(results[0]->tree, results[1]->tree);
        QVERIFY(results[0]->time < results[1]->time);
        const auto store = open(repo);
        QCOMPARE(results[0]->tree, snapshot(store));
        const QList<je::Checkpoint> expected{*results[1], *results[0]};
        QCOMPARE(je::checkpoints(store), expected);

        repo.write("huge.log", QByteArray(5 * 1024 * 1024, 'x'));
        queue.takeHandoff(this, done);
        QTRY_COMPARE_WITH_TIMEOUT(results.size(), 3, 20000);
        QVERIFY(!results[2]);
        QVERIFY(!errors.last().isEmpty());
        QCOMPARE(recorded.size(), 2);
        QCOMPARE(je::checkpoints(store), expected);
        queue.takeHandoff(this, done);
        queue.setProject({});
        QTest::qWait(500);
        QCOMPARE(results.size(), 3);
    }

    void normalExitKeepsPendingWrites() {
        const QString folder = qEnvironmentVariable("JEDITOR_TEST_EXIT_STORE");
        if (!folder.isEmpty()) {
            je::CheckpointQueue queue(folder);
            queue.setProject(QDir::currentPath());
            // 必須讓下一筆排到應用程式結束時才輪到 / Keep the next write queued until application teardown.
            static QSemaphore closing;
            auto running = std::make_shared<QSemaphore>();
            queue.run(nullptr, [running](const je::CheckpointStore&, const QString&) {
                running->release();
                if (closing.tryAcquire(1, 10000)) {
                    QThread::msleep(100);
                }
            });
            QVERIFY(running->tryAcquire(1, 10000));
            qAddPostRoutine([] { closing.release(); });
            queue.run(nullptr, [](const je::CheckpointStore& store, const QString&) {
                if (store.isValid()) {
                    put(store.folder + "/stale", "unexpected");
                }
            });
            queue.keep([](const je::CheckpointStore& store, const QString&) {
                if (store.isValid()) {
                    put(store.folder + "/kept", "saved");
                }
            });
            return;
        }
        TestRepo repo;
        repo.init();
        const auto store = open(repo);
        QVERIFY(store.isValid());
        QProcess child;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("JEDITOR_TEST_EXIT_STORE", store_.path());
        child.setProcessEnvironment(env);
        child.setWorkingDirectory(repo.dir.path());
        child.start(QCoreApplication::applicationFilePath(), {"normalExitKeepsPendingWrites"});
        QVERIFY(child.waitForFinished(20000));
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QCOMPARE(child.exitCode(), 0);
        QVERIFY(!QFile::exists(store.folder + "/stale"));
        QFile saved(store.folder + "/kept");
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), QByteArray("saved"));
    }

    void theQueueWorksInOrderAndForgetsTheOldProject() {
        TestRepo repo;
        repo.init();
        je::CheckpointQueue queue(store_.path());
        queue.setProject(repo.dir.path());
        QSignalSpy recorded(&queue, &je::CheckpointQueue::recorded);
        QStringList order;
        queue.take(je::Checkpoint::Kind::Automatic, {}, this, [&order](const auto& point, const QString&) { order.append(point ? "first" : "failed"); });
        queue.run(this, [](const je::CheckpointStore&, const QString&) {}, [&order] { order.append("second"); });
        QTRY_COMPARE(order, (QStringList{"first", "second"}));
        QCOMPARE(recorded.size(), 1);
        queue.take(je::Checkpoint::Kind::Automatic, {}, this, [&order](const auto&, const QString&) { order.append("stale"); });
        queue.setProject({});
        QTest::qWait(500);
        QCOMPARE(order.size(), 2);
    }
};

QTEST_GUILESS_MAIN(TestCheckpoints)
#include "test_checkpoints.moc"
