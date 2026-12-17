#include "core/GitRepository.h"

#include <QDir>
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
