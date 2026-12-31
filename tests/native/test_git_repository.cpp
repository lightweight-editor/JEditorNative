#include "core/GitRepository.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kGitTimeoutMs = 30000;

bool runGit(const QString& directory, const QStringList& arguments) {
    QProcess process;
    process.setWorkingDirectory(directory);
    process.start(QStringLiteral("git"), arguments);
    return process.waitForFinished(kGitTimeoutMs) && process.exitCode() == 0;
}

void writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
}

}  // namespace

class TestGitRepository : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        if (QStandardPaths::findExecutable(QStringLiteral("git")).isEmpty()) {
            QSKIP("git is not on PATH");
        }
    }

    // 別的程式一直改檔時，狀態不能一次接一次地讀；使用者自己做的事仍然馬上看得到
    // While other programs keep changing files the status is not read time after time, and what the user does still shows at once.
    void changesMadeElsewhereLeaveGitTimeToRest() {
        QTemporaryDir dir;
        QVERIFY(runGit(dir.path(), {"init", "-q", "-b", "main"}));
        je::GitRepository repository;
        QSignalSpy read(&repository, &je::GitRepository::statusChanged);
        repository.setProjectRoot(dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kGitTimeoutMs);
        QTest::qWait(2 * je::GitRepository::kRefreshDelayMs);
        read.clear();
        constexpr int kSpanMs = 3000;
        QElapsedTimer timer;
        timer.start();
        // 休息的時間跟著上一次讀取花的時間走，慢的電腦上可能比這段時間還長，所以至少等到讀過一次
        // The rest follows from how long the last reading took and can outlast the span on a slow computer, so wait for one reading at least.
        constexpr int kLongestMs = je::GitRepository::kLongestRestMs + kGitTimeoutMs;
        while (!timer.hasExpired(kSpanMs) || (read.isEmpty() && !timer.hasExpired(kLongestMs))) {
            repository.scheduleQuietRefresh();
            QTest::qWait(10);
        }
        // 會讀，但每次之間至少隔著延遲 / It is read, with at least the delay in between.
        QVERIFY(!read.isEmpty());
        QVERIFY2(read.size() <= timer.elapsed() / je::GitRepository::kRefreshDelayMs, qPrintable(QString::number(read.size())));
        read.clear();
        repository.scheduleQuietRefresh();
        repository.scheduleRefresh();
        QTRY_VERIFY_WITH_TIMEOUT(!read.isEmpty(), kGitTimeoutMs);
    }

    // 只在測試自己建立的暫存倉庫裡動作 / Only ever touches a temporary repository the test creates.
    void statusCommitAndHeadTextFollowTheRepository() {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(runGit(root, {"init", "-q", "-b", "main"}));
        QVERIFY(runGit(root, {"config", "user.name", "Test"}));
        QVERIFY(runGit(root, {"config", "user.email", "test@example.invalid"}));
        QVERIFY(runGit(root, {"config", "commit.gpgsign", "false"}));
        writeFile(QDir(root).filePath("a.py"), "x = 1\r\ny = 2\r\n");
        QVERIFY(runGit(root, {"add", "a.py"}));
        QVERIFY(runGit(root, {"commit", "-q", "-m", "first"}));
        QVERIFY(QDir(root).mkdir("sub"));
        writeFile(QDir(root).filePath("sub/new.txt"), "hello\n");
        writeFile(QDir(root).filePath("a.py"), "x = 1\r\ny = 3\r\n");

        je::GitRepository repository;
        QSignalSpy statusSpy(&repository, &je::GitRepository::statusChanged);
        repository.setProjectRoot(QDir(root).filePath("sub"));
        QTRY_VERIFY_WITH_TIMEOUT(!repository.status().headOid.isEmpty(), kGitTimeoutMs);
        QCOMPARE(QDir(repository.root()), QDir(root));
        QCOMPARE(repository.status().branch, QString("main"));
        QCOMPARE(repository.status().files.size(), 2);
        QCOMPARE(repository.relativePath(QDir(root).filePath("sub/new.txt")), QString("sub/new.txt"));
        QVERIFY(repository.relativePath(QDir::tempPath()).isEmpty());

        bool fetched = false;
        QString headText;
        repository.fetchHeadText(QDir(root).filePath("a.py"), this, [&](bool ok, const QString& text) {
            fetched = ok;
            headText = text;
        });
        QTRY_VERIFY_WITH_TIMEOUT(fetched, kGitTimeoutMs);
        QCOMPARE(headText, QString("x = 1\ny = 2\n"));

        QSignalSpy headSpy(&repository, &je::GitRepository::headChanged);
        bool committed = false;
        repository.runCommand("Commit", {"commit", "-q", "-a", "-F", "-"}, "second\n", [&](bool ok) { committed = ok; });
        QTRY_VERIFY_WITH_TIMEOUT(committed, kGitTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(headSpy.count() > 0, kGitTimeoutMs);
        QCOMPARE(repository.status().files.size(), 1);
        QVERIFY(repository.status().files[0].untracked);
    }

    // Commit 面板用的命令組合：路徑由標準輸入以 NUL 分隔傳入，只提交勾選的檔案，再還原另一個
    // The Commit panel's command sequence: paths come NUL-separated on standard input, only the ticked
    // files are committed, and another one is rolled back.
    void partialCommitAndRollbackThroughPathspecFiles() {
        QTemporaryDir dir;
        const QString root = dir.path();
        QVERIFY(runGit(root, {"init", "-q", "-b", "main"}));
        QVERIFY(runGit(root, {"config", "user.name", "Test"}));
        QVERIFY(runGit(root, {"config", "user.email", "test@example.invalid"}));
        QVERIFY(runGit(root, {"config", "commit.gpgsign", "false"}));
        writeFile(QDir(root).filePath("a.txt"), "a\n");
        writeFile(QDir(root).filePath("b.txt"), "b\n");
        QVERIFY(runGit(root, {"add", "."}));
        QVERIFY(runGit(root, {"commit", "-q", "-m", "first"}));
        writeFile(QDir(root).filePath("a.txt"), "a2\n");
        writeFile(QDir(root).filePath("b.txt"), "b2\n");
        writeFile(QDir(root).filePath("new file.txt"), "n\n");

        je::GitRepository repository;
        repository.setProjectRoot(root);
        QTRY_VERIFY_WITH_TIMEOUT(repository.status().files.size() == 3, kGitTimeoutMs);
        const QByteArray paths("a.txt\0new file.txt\0", sizeof("a.txt\0new file.txt\0") - 1);
        const QStringList pathspec{"--pathspec-from-file=-", "--pathspec-file-nul"};
        int finished = 0;
        repository.runCommand("Add", QStringList{"add", "-A"} + pathspec, paths, [&](bool ok) { finished += ok ? 1 : 0; });
        repository.runCommand("Commit", QStringList{"commit", "-m", "partial"} + pathspec, paths,
                              [&](bool ok) { finished += ok ? 1 : 0; });
        repository.runCommand("Rollback", QStringList{"restore", "--source=HEAD", "--staged", "--worktree"} + pathspec,
                              QByteArray("b.txt", 5).append('\0'), [&](bool ok) { finished += ok ? 1 : 0; });
        QTRY_COMPARE_WITH_TIMEOUT(finished, 3, kGitTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(repository.status().files.isEmpty(), kGitTimeoutMs);
        QFile b(QDir(root).filePath("b.txt"));
        QVERIFY(b.open(QIODevice::ReadOnly));
        QCOMPARE(b.readAll().trimmed(), QByteArray("b"));
    }

    void saveRetriesOnlyForTheSameProjectAndBranch() {
        QTemporaryDir dir;
        const auto root = dir.path();
        QVERIFY(runGit(root, {"init", "-q", "-b", "main"}));
        je::GitRepository repo;
        repo.setProjectRoot(root);
        QTRY_COMPARE_WITH_TIMEOUT(repo.status().branch, "main", kGitTimeoutMs);
        std::function<void()> resume;
        const auto pending = [&resume](std::function<void()> retry) {
            resume = std::move(retry);
            return false;
        };
        int retries = 0;
        const auto retry = [&retries] { ++retries; };
        QVERIFY(!repo.prepareWrite(this, pending, retry));
        resume();
        QTRY_COMPARE_WITH_TIMEOUT(retries, 1, kGitTimeoutMs);
        QVERIFY(!repo.prepareWrite(this, pending, retry));
        QVERIFY(runGit(root, {"switch", "--orphan", "another"}));
        QSignalSpy finished(&repo, &je::GitRepository::commandFinished);
        resume();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kGitTimeoutMs);
        QCOMPARE(retries, 1);
        QTRY_COMPARE_WITH_TIMEOUT(repo.status().branch, "another", kGitTimeoutMs);
        QVERIFY(!repo.prepareWrite(this, pending, retry));
        repo.setProjectRoot({});
        resume();
        QCOMPARE(retries, 1);
        QVERIFY(!repo.prepareWrite(this, {}, retry));
    }

    void tasksAreSerializedOnTheWriteLaneAndRunOutsideTheGuiThread() {
        QTemporaryDir dir;
        QVERIFY(runGit(dir.path(), {"init", "-q", "-b", "main"}));
        je::GitRepository repo;
        repo.setProjectRoot(dir.path());
        QTRY_COMPARE_WITH_TIMEOUT(repo.status().branch, "main", kGitTimeoutMs);
        const auto gui = QThread::currentThread();
        auto worker = std::make_shared<bool>(false);
        QStringList order;
        repo.runTask(je::GitRepository::Lane::Write, this, [worker, gui](const je::GitContext&) {
            *worker = gui != QThread::currentThread();
        }, [&order] { order.append("worker"); });
        repo.run({"status"}, je::GitRepository::Lane::Write, this, [&order](bool ok, const QByteArray&, const QString&) {
            QVERIFY(ok);
            order.append("process");
        });
        QTRY_COMPARE_WITH_TIMEOUT(order.size(), 2, kGitTimeoutMs);
        QCOMPARE(order, QStringList({"worker", "process"}));
        QVERIFY(*worker);
    }

    void aFolderOutsideAnyRepositoryIsNotValid() {
        QTemporaryDir dir;
        je::GitRepository repository;
        repository.setProjectRoot(dir.path());
        QTest::qWait(500);
        // 暫存資料夾可能剛好在某個倉庫底下；那樣就略過 / The temp folder may sit inside a repository; skip then.
        if (repository.isValid()) {
            QSKIP("the temporary folder is inside a Git repository");
        }
        bool called = false;
        repository.run({"status"}, je::GitRepository::Lane::Read, this, [&](bool ok, const QByteArray&, const QString&) {
            called = true;
            QVERIFY(!ok);
        });
        QVERIFY(called);
    }
};

QTEST_GUILESS_MAIN(TestGitRepository)
#include "test_git_repository.moc"
