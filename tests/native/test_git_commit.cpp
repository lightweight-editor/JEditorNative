#include "GitFixture.h"
#include "core/GitCommit.h"
#include "core/GitHistory.h"

#include <QStandardPaths>

namespace {

je::GitCommitRequest select(const TestRepo& repo, const je::GitPatch& patch, int index) {
    je::GitCommitRequest request;
    request.head = QString::fromUtf8(repo.git({"rev-parse", "HEAD"}).trimmed());
    request.branch = QStringLiteral("main");
    request.message = QStringLiteral("partial");
    request.files.append({patch.path, patch.fingerprint, {index}});
    return request;
}

}  // namespace

class TestGitCommit : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        if (QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("git is not on PATH");
        }
        QVERIFY(settings_.isValid());
        qputenv("GIT_CONFIG_GLOBAL", settings_.filePath("gitconfig").toUtf8());
        qputenv("GIT_CONFIG_NOSYSTEM", "1");
    }

    void partialCommitKeepsOtherStagedAndUnstagedChanges() {
        TestRepo temp;
        temp.init();
        temp.git({"add", "other.txt"});
        temp.write("other.txt", "newer still\n");
        QString error;
        const auto patch = je::readGitPatch(temp.context(), "example.txt", &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(patch.hunks.size(), 2);
        const auto before = temp.git({"diff", "--cached", "--", "other.txt"});
        const auto working = temp.git({"diff", "--", "other.txt"});
        const auto result = je::applyGitSelection(temp.context(), select(temp, patch, 1));
        QVERIFY2(result.ok, qPrintable(result.output));
        QVERIFY(result.committed);
        QCOMPARE(temp.git({"show", "HEAD:example.txt"}), "one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nTEN\n");
        QCOMPARE(temp.git({"show", ":example.txt"}), temp.git({"show", "HEAD:example.txt"}));
        QCOMPARE(temp.git({"diff", "--cached", "--", "other.txt"}), before);
        QCOMPARE(temp.git({"diff", "--", "other.txt"}), working);
        QCOMPARE(result.remaining.size(), 1);
        QCOMPARE(result.remaining.at(0).hunks.size(), 1);
        QCOMPARE(result.remaining.at(0).hunks.at(0).id, patch.hunks.at(0).id);
        QVERIFY(temp.git({"diff", "--", "example.txt"}).contains("+extra"));
    }

    void stageThenCommitExactSelection() {
        TestRepo temp;
        temp.init();
        QString error;
        const auto patch = je::readGitPatch(temp.context(), "example.txt", &error);
        auto request = select(temp, patch, 0);
        request.stageOnly = true;
        auto result = je::applyGitSelection(temp.context(), request);
        QVERIFY2(result.ok, qPrintable(result.output));
        QVERIFY(!result.committed);
        const auto staged = temp.git({"diff", "--cached"});
        QVERIFY(staged.contains("+ONE"));
        QVERIFY(!staged.contains("+TEN"));
        request.stageOnly = false;
        result = je::applyGitSelection(temp.context(), request);
        QVERIFY2(result.ok, qPrintable(result.output));
        QCOMPARE(temp.git({"diff", "--cached"}), QByteArray{});
        QVERIFY(temp.git({"diff"}).contains("+TEN"));
    }

    void staleOrOverlappingChangesLeaveStagingAndHeadAlone() {
        TestRepo temp;
        temp.init();
        QString error;
        const auto patch = je::readGitPatch(temp.context(), "example.txt", &error);
        auto request = select(temp, patch, 1);
        const auto head = temp.git({"rev-parse", "HEAD"});
        temp.write("example.txt", "entirely different\n");
        QVERIFY(!je::applyGitSelection(temp.context(), request).ok);
        QCOMPARE(temp.git({"diff", "--cached"}), QByteArray{});
        temp.git({"add", "example.txt"});
        const auto staged = temp.git({"diff", "--cached"});
        temp.write("example.txt", "ONE\nextra\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nTEN\n");
        QVERIFY(!je::applyGitSelection(temp.context(), request).ok);
        request.stageOnly = true;
        QVERIFY(!je::applyGitSelection(temp.context(), request).ok);
        request.files = {je::GitSelection{"example.txt", {}, {}}};
        QVERIFY(!je::applyGitSelection(temp.context(), request).ok);
        QCOMPARE(temp.git({"diff", "--cached"}), staged);
        QCOMPARE(temp.git({"rev-parse", "HEAD"}), head);
    }

    void explicitFilesUseLiteralPathspecsAndAmendDoesNotConsumeStaging() {
        TestRepo temp;
        temp.init();
        temp.git({"add", "other.txt"});
        const auto staged = temp.git({"diff", "--cached"});
        temp.write("item[1].txt", "literal\n");
        temp.write("item1.txt", "not selected\n");
        je::GitCommitRequest request;
        request.head = QString::fromUtf8(temp.git({"rev-parse", "HEAD"}).trimmed());
        request.branch = "main";
        request.message = "new file";
        request.files = {je::GitSelection{"item[1].txt", {}, {}}};
        const auto added = je::applyGitSelection(temp.context(), request);
        QVERIFY2(added.ok, qPrintable(added.output));
        QCOMPARE(temp.git({"show", "HEAD:item[1].txt"}), "literal\n");
        QCOMPARE(temp.git({"diff", "--cached"}), staged);
        request.head = QString::fromUtf8(temp.git({"rev-parse", "HEAD"}).trimmed());
        request.files.clear();
        request.amend = true;
        request.message = "edited";
        const auto amended = je::applyGitSelection(temp.context(), request);
        QVERIFY2(amended.ok, qPrintable(amended.output));
        QCOMPARE(temp.git({"diff", "--cached"}), staged);
        QCOMPARE(temp.git({"log", "-1", "--format=%s"}).trimmed(), "edited");
        QVERIFY(temp.git({"ls-files", "--others"}).contains("item1.txt"));
    }

    void mixedWholeAndHunkSelectionHandlesDeletionInsertionAndNoFinalNewline() {
        TestRepo temp;
        temp.init();
        temp.write("example.txt", "before\none\ntwo\nthree\nfive\nsix\nseven\neight\nnine\nlast");
        temp.write("文件.txt", "payload\n");
        QString error;
        const auto patch = je::readGitPatch(temp.context(), "example.txt", &error);
        QCOMPARE(patch.hunks.size(), 3);
        auto request = select(temp, patch, 1);
        request.files[0].hunks.insert(2);
        request.files.append(je::GitSelection{"文件.txt", {}, {}});
        request.signOff = true;
        const auto result = je::applyGitSelection(temp.context(), request);
        QVERIFY2(result.ok, qPrintable(result.output));
        QCOMPARE(temp.git({"show", "HEAD:example.txt"}), "one\ntwo\nthree\nfive\nsix\nseven\neight\nnine\nlast");
        QCOMPARE(temp.git({"show", "HEAD:文件.txt"}), "payload\n");
        QVERIFY(temp.git({"log", "-1", "--format=%B"}).contains("Signed-off-by: Unit Tests"));
        QVERIFY(temp.git({"diff", "--", "example.txt"}).contains("+before"));
    }

    void branchSwitchAndCancellationCannotStartACommit() {
        TestRepo temp;
        temp.init();
        QString error;
        const auto patch = je::readGitPatch(temp.context(), "example.txt", &error);
        const auto request = select(temp, patch, 0);
        auto ctx = temp.context();
        ctx.cancelled->store(true);
        QVERIFY(!je::applyGitSelection(ctx, request).ok);
        temp.git({"switch", "-c", "another"});
        QVERIFY(!je::applyGitSelection(temp.context(), request).ok);
        QCOMPARE(temp.git({"rev-parse", "HEAD"}).trimmed(), request.head.toUtf8());
        QCOMPARE(temp.git({"diff", "--cached"}), QByteArray{});
    }

    void initialCommitKeepsStagedFilesFromOtherLists() {
        TestRepo temp;
        temp.git({"init", "-b", "main"});
        temp.git({"config", "user.email", "test@example.invalid"});
        temp.git({"config", "user.name", "Unit Tests"});
        temp.write("other.txt", "other\n");
        temp.write("new.txt", "new\n");
        temp.git({"add", "other.txt"});
        je::GitCommitRequest request;
        request.files.append(je::GitSelection{"new.txt", {}, {}});
        request.branch = "main";
        request.message = "first";
        const auto result = je::applyGitSelection(temp.context(), request);
        QVERIFY2(result.ok, qPrintable(result.output));
        QCOMPARE(temp.git({"ls-tree", "--name-only", "HEAD"}).trimmed(), "new.txt");
        QCOMPARE(temp.git({"diff", "--cached", "--name-only"}).trimmed(), "other.txt");
    }

    void affectedFilesPreserveBothRenamePaths() {
        TestRepo temp;
        temp.init();
        temp.git({"restore", "."});
        temp.git({"mv", "example.txt", "移動 [1].txt"});
        temp.git({"commit", "-m", "rename"});
        const auto files = je::readAffectedFiles(temp.context(), "HEAD");
        QVERIFY2(files.error.isEmpty(), qPrintable(files.error));
        QCOMPARE(files.paths, QStringList({"移動 [1].txt"}));
        QCOMPARE(files.oldPaths, QStringList({"example.txt"}));
    }

    void replacingAFileWithADirectoryCannotIncludeUnselectedChildren() {
        TestRepo temp;
        temp.init();
        QVERIFY(QFile::remove(temp.dir.filePath("example.txt")));
        QVERIFY(QDir(temp.dir.path()).mkdir("example.txt"));
        temp.write("example.txt/other-list.txt", "belongs to another changelist");
        je::GitCommitRequest request;
        request.head = QString::fromUtf8(temp.git({"rev-parse", "HEAD"}).trimmed());
        request.branch = "main";
        request.message = "delete only";
        request.files.append(je::GitSelection{"example.txt", {}, {}});
        const auto result = je::applyGitSelection(temp.context(), request);
        QVERIFY(!result.ok);
        QCOMPARE(temp.git({"rev-parse", "HEAD"}).trimmed(), request.head.toUtf8());
        QCOMPARE(temp.git({"diff", "--cached"}), QByteArray{});
    }

    void failedCommitNeverStagesTheSelection() {
        TestRepo temp;
        temp.init();
        temp.git({"config", "user.email", ""});
        temp.git({"config", "user.name", ""});
        temp.git({"add", "other.txt"});
        const auto staged = temp.git({"diff", "--cached"});
        QString error;
        const auto patch = je::readGitPatch(temp.context(), "example.txt", &error);
        auto request = select(temp, patch, 1);
        const auto result = je::applyGitSelection(temp.context(), request);
        QVERIFY(!result.ok);
        QVERIFY(!result.committed);
        QCOMPARE(temp.git({"diff", "--cached"}), staged);
        QCOMPARE(temp.git({"rev-parse", "HEAD"}).trimmed(), request.head.toUtf8());
    }

private:
    QTemporaryDir settings_;
};

QTEST_GUILESS_MAIN(TestGitCommit)
#include "test_git_commit.moc"
