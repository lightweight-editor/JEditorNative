#include "GitFixture.h"

#include "core/GitParse.h"
#include "core/GitRepository.h"
#include "core/LaunchRequest.h"
#include "core/Settings.h"
#include "core/WorktreeCleanup.h"
#include "ui/GitWorktreeDialogs.h"
#include "ui/WorktreeCleanupDialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QTreeWidget>
#include <QtConcurrentRun>

namespace {

constexpr int kTimeoutMs = 60000;
using State = je::WorktreeVerdict::State;

// 替身 gh：分支的答案在同名的檔案裡 / A stand-in gh: the answer for a branch is in the file of that name.
const char* const kFakeClient = "import os, sys\n"
                                "args = sys.argv[1:]\n"
                                "path = os.path.join(os.path.dirname(os.path.abspath(__file__)), args[args.index('--head') + 1] + '.json')\n"
                                "print(open(path).read() if args[:2] == ['pr', 'list'] and os.path.exists(path) else '[]')\n";

QJsonObject request(int number, const QString& state, const QString& commit, const QString& conclusion = {}) {
    QJsonArray checks;
    if (!conclusion.isEmpty()) {
        checks.append(QJsonObject{{"__typename", "CheckRun"}, {"name", "build"}, {"status", "COMPLETED"}, {"conclusion", conclusion}});
    }
    return {{"number", number}, {"state", state}, {"headRefOid", commit}, {"url", "https:" "//example.invalid/pull"}, {"isCrossRepository", false}, {"statusCheckRollup", checks}};
}

QByteArray json(const QJsonArray& array) {
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

/// 一個倉庫和它的工作樹；工作樹放在倉庫旁邊 / A repository and its worktrees, which are kept beside it.
struct WithWorktrees {
    TestRepo repo;
    QTemporaryDir parent = temporaryGitDirectory();

    void init() const {
        repo.init();
        repo.git({"checkout", "-q", "--", "."});
        repo.write(".gitignore", ".env\nnotes/\nbuild/\nnode_modules/\n");
        repo.git({"add", ".gitignore"});
        repo.git({"commit", "-q", "-m", "ignore"});
        repo.write(".env", "TOKEN=1");
    }
    QString folder(const QString& branch) const { return QDir(parent.path()).filePath(branch); }
    void add(const QString& branch) const { repo.git({"worktree", "add", "-q", "-b", branch, folder(branch)}); }
    void write(const QString& branch, const QString& path, const QByteArray& text) const {
        const QString file = QDir(folder(branch)).filePath(path);
        QVERIFY(QDir().mkpath(QFileInfo(file).path()));
        QFile out(file);
        QVERIFY(out.open(QIODevice::WriteOnly));
        QCOMPARE(out.write(text), text.size());
    }
    QString commit(const QString& branch, const QString& file) const {
        write(branch, file, "x\n");
        repo.git({"-C", folder(branch), "add", "."});
        repo.git({"-C", folder(branch), "commit", "-q", "-m", "add " + file});
        return head(branch);
    }
    QString head(const QString& branch) const { return QString::fromLatin1(repo.git({"rev-parse", branch}).trimmed()); }
    void merge(const QString& branch) const { repo.git({"merge", "-q", "--no-ff", "-m", "merge " + branch, branch}); }
    je::GitWorktree worktree(const QString& branch) const {
        for (const je::GitWorktree& each : je::parseWorktrees(repo.git(je::worktreeListArguments()))) {
            if (each.branch == branch) {
                return each;
            }
        }
        return {};
    }
    je::WorktreeVerdict judge(const QString& branch, const std::optional<je::BranchRequest>& found = {}, const QStringList& inUse = {}) const {
        je::GitContext git = repo.context();
        git.root = folder(branch);
        return je::judgeWorktree(git, worktree(branch), repo.dir.path(), found, inUse);
    }
};

void prepareRequests(const WithWorktrees& work, const QTemporaryDir& tools) {
    work.init();
    for (const QString& branch : {"done", "secret", "open", "onward"}) {
        work.add(branch);
        work.commit(branch, branch + ".py");
    }
    const QString merged = work.head("onward");
    work.commit("onward", "more.py");
    work.write("secret", ".env", "TOKEN=2");
    const auto save = [&tools](const QString& name, const QByteArray& text) {
        QFile file(tools.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(text) == text.size());
    };
    save("gh_fake.py", kFakeClient);
    save("done.json", json({request(1, "CLOSED", work.head("done")), request(2, "MERGED", work.head("done"))}));
    save("secret.json", json({request(3, "MERGED", work.head("secret"))}));
    save("open.json", json({request(4, "OPEN", work.head("open"), "FAILURE")}));
    save("onward.json", json({request(5, "MERGED", merged)}));
}

}  // namespace

class TestWorktreeCleanup : public QObject {
    Q_OBJECT

private slots:
    void requestsOfABranchAreRead() {
        QVERIFY(je::branchPullRequestsArguments("topic/one").contains("topic/one"));
        QVERIFY(je::branchPullRequestsArguments("--web").isEmpty() && je::branchMergeRequestsArguments("-x").isEmpty());
        QVERIFY(je::branchMergeRequestsArguments("topic/a&b").last().contains("source_branch=topic%2Fa%26b"));
        const QString commit(40, 'a');
        const auto read = je::parseBranchPullRequests(json({request(12, "OPEN", commit, "FAILURE"), request(13, "MERGED", "--force"), request(0, "OPEN", commit)}));
        QCOMPARE(read.size(), 1);
        QCOMPARE(read.first().number, 12);
        QCOMPARE(read.first().checks.failed, 1);
        QVERIFY(je::hasFailedChecks(read.first()));
        QCOMPARE(je::requestText(read.first(), je::Forge::GitHub), QString("#12 open, checks failed"));
        QVERIFY(je::parseBranchPullRequests("no JSON").isEmpty());

        const QJsonObject merged{{"iid", 5}, {"state", "merged"}, {"sha", commit}, {"source_project_id", 3}, {"target_project_id", 4}};
        const auto requests = je::parseBranchMergeRequests(json({merged}));
        QCOMPARE(requests.size(), 1);
        QVERIFY(requests.first().fromFork);
        QCOMPARE(je::requestText(requests.first(), je::Forge::GitLab), QString("!5 merged"));
        QCOMPARE(je::parsePipelineState(json({QJsonObject{{"status", "running"}}})).pending, 1);
        QCOMPARE(je::parsePipelineState("[]"), je::CheckCounts());
    }

    void onlyMergedAndCleanWorktreesAreFinished() {
        const WithWorktrees work;
        work.init();
        for (const QString& branch : {"fresh", "merged", "ahead", "squashed", "dirty"}) {
            work.add(branch);
        }
        // 剛開的分支也在 main 裡，但還沒做過事 / A new branch is in main as well, but nothing was done on it.
        QCOMPARE(work.judge("fresh").state, State::Untouched);
        work.commit("merged", "a.py");
        QCOMPARE(work.judge("merged").state, State::NotMerged);
        work.merge("merged");
        const je::WorktreeVerdict merged = work.judge("merged");
        QCOMPARE(merged.state, State::Finished);
        QCOMPARE(merged.base, QString("main"));
        QVERIFY(merged.bytes > 0);
        QCOMPARE(work.judge("merged", {}, {work.folder("merged") + "/src"}).state, State::InUse);
        QCOMPARE(work.judge("merged", {}, {work.folder("merged") + "2"}).state, State::Finished);

        // 壓縮合併後，main 裡找不到它的提交，要靠 PR / After a squash merge main does not have its commits, so the pull request tells.
        const QString squashed = work.commit("squashed", "b.py");
        QCOMPARE(work.judge("squashed", je::BranchRequest{3, "OPEN", squashed, {}, false, {}}).state, State::NotMerged);
        QCOMPARE(work.judge("squashed", je::BranchRequest{3, "MERGED", squashed, {}, false, {}}).state, State::Finished);
        QCOMPARE(work.judge("squashed", je::BranchRequest{3, "MERGED", squashed, {}, false, {}}).base, QString());
        work.commit("squashed", "c.py");
        QCOMPARE(work.judge("squashed", je::BranchRequest{3, "MERGED", squashed, {}, false, {}}).state, State::MoreCommits);

        work.commit("dirty", "d.py");
        work.merge("dirty");
        work.write("dirty", "new.txt", "not added");
        // 使用者設定不顯示未追蹤的檔案時也一樣 / Also when the user's settings hide untracked files.
        work.repo.git({"config", "status.showUntrackedFiles", "no"});
        QCOMPARE(work.judge("dirty").state, State::Changed);
        work.repo.git({"worktree", "lock", work.folder("merged")});
        QCOMPARE(work.judge("merged").state, State::Locked);
        work.repo.git({"-C", work.folder("fresh"), "checkout", "-q", "--detach"});
        je::GitWorktree detached = work.worktree("merged");
        detached.locked = false;
        detached.branch.clear();
        QCOMPARE(je::judgeWorktree(work.repo.context(), detached, work.repo.dir.path(), {}, {}).state, State::Detached);
    }

    void ignoredFilesThatExistOnlyThereAreNamed() {
        const WithWorktrees work;
        work.init();
        work.add("topic");
        work.commit("topic", "a.py");
        work.commit("topic", "CMakeLists.txt");
        work.merge("topic");
        work.write("topic", ".env", "TOKEN=1");
        work.write("topic", "build/out.o", "object");
        work.write("topic", "node_modules/pkg/index.js", "x");
        QCOMPARE(work.judge("topic").onlyHere, QStringList());
        // 改過的 .env 和主要工作樹的不同，另外的筆記也只有這裡有 / A changed .env differs from the main one, and the notes exist only here.
        work.write("topic", ".env", "TOKEN=2");
        work.write("topic", "notes/plan.md", "plan");
        const je::WorktreeVerdict verdict = work.judge("topic");
        QCOMPARE(verdict.state, State::Finished);
        QCOMPARE(verdict.onlyHere, (QStringList{".env", "notes/"}));
    }

    // env、bin、out 也可能是使用者自己的檔案或資料夾，沒有證據就要列出來 / env, bin and out can be files and folders of the user's own. Without evidence
    // they are listed.
    void ambiguousNamesNeedEvidence() {
        const WithWorktrees work;
        work.init();
        work.repo.write(".git/info/exclude", "env\nbin/\nout/\n");
        const auto fill = [&work](const QString& branch) {
            work.write(branch, "bin/tool.py", "written by hand");
            work.write(branch, "build/notes.txt", "written by hand");
            work.write(branch, "out/results.csv", "took a week");
        };
        work.add("own");
        work.commit("own", "a.py");
        work.merge("own");
        fill("own");
        work.write("own", "env", "PASSWORD=1");
        QCOMPARE(work.judge("own").onlyHere, (QStringList{"env", "bin/", "build/", "out/"}));

        work.add("built");
        work.commit("built", "CMakeLists.txt");
        work.commit("built", "app.csproj");
        work.merge("built");
        fill("built");
        work.write("built", "env/pyvenv.cfg", "home = C:/Python");
        QCOMPARE(work.judge("built").onlyHere, QStringList());
    }

    void linkedFoldersSurviveARemoval() {
#ifndef Q_OS_WIN
        QSKIP("only Git on Windows follows such links");
#else
        const WithWorktrees work;
        work.init();
        work.add("topic");
        QTemporaryDir shared;
        QVERIFY(QDir(shared.path()).mkpath("pkg"));
        QFile precious(shared.filePath("pkg/file.txt"));
        QVERIFY(precious.open(QIODevice::WriteOnly) && precious.write("precious") > 0);
        precious.close();
        const QString link = QDir::toNativeSeparators(work.folder("topic") + "/node_modules");
        QProcess process;
        process.start("cmd.exe", {"/c", "mklink", "/J", link, QDir::toNativeSeparators(shared.path())});
        QVERIFY(process.waitForFinished() && process.exitCode() == 0);
        QVERIFY(QFile::exists(link + "/pkg/file.txt"));
        QCOMPARE(je::removeWorktree(work.repo.context(), work.worktree("topic"), false), QString());
        QVERIFY(!QDir(work.folder("topic")).exists());
        QVERIFY(precious.exists());
#endif
    }

    void whatChangedInTheMeantimeStays() {
        const WithWorktrees work;
        work.init();
        work.add("topic");
        const QString before = work.head("topic");
        const je::GitWorktree worktree = work.worktree("topic");
        work.write("topic", "new.txt", "x");
        QVERIFY(je::removeWorktree(work.repo.context(), worktree, false).contains("new.txt"));
        QVERIFY(QFile::exists(work.folder("topic") + "/new.txt"));
        const QString after = work.commit("topic", "new.txt");
        QVERIFY(!je::removeWorktree(work.repo.context(), worktree, false).isEmpty());
        QVERIFY(QDir(work.folder("topic")).exists());
        QCOMPARE(je::removeWorktree(work.repo.context(), work.worktree("topic"), false), QString());
        // 分支又往前走了，不刪 / The branch moved on, so it is kept.
        QVERIFY(!je::deleteFinishedBranch(work.repo.context(), "topic", before).isEmpty());
        QCOMPARE(work.head("topic"), after);
        work.repo.git({"config", "branch.topic.remote", "origin"});
        QCOMPARE(je::deleteFinishedBranch(work.repo.context(), "topic", after), QString());
        QVERIFY(!work.repo.git({"branch"}).contains("topic"));
        QVERIFY(!work.repo.git({"config", "--local", "--list"}).contains("branch.topic"));
    }

    void cleanupWaitsForReadersAndRechecksBeforeRemoval() {
        const WithWorktrees work;
        work.init();
        work.add("topic");
        const auto topic = work.worktree("topic");
        const auto git = work.repo.context();
        auto reader = git;
        reader.root = topic.path + "/.";
        const auto access = je::gitFolderAccess(reader.root);
        QCOMPARE(access.get(), je::gitFolderAccess(topic.path).get());
        QVERIFY(access.get() != je::gitFolderAccess(git.root).get());
        const QStringList command{"rev-parse", "HEAD"};
        QVERIFY(je::runGitWorker(reader, command).ok);
        QReadLocker held(access.get());
        auto removal = QtConcurrent::run([git, topic] { return je::removeWorktree(git, topic, false); });
        // 寫入排隊時 Qt 會拒絕新的讀取，不靠固定延遲猜哪一邊先執行。
        // A queued writer stops new readers. Observe it instead of guessing the scheduling order with a sleep.
        const auto queued = [&access] {
            if (!access->tryLockForRead()) {
                return true;
            }
            access->unlock();
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(queued() || removal.isFinished(), kTimeoutMs);
        QVERIFY(!removal.isFinished());
        QVERIFY(!je::runGitWorker(reader, command).ok);
        QVERIFY(je::runGitWorker(git, command).ok);
        work.write("topic", "late.txt", "keep me");
        held.unlock();
        QTRY_VERIFY_WITH_TIMEOUT(removal.isFinished(), kTimeoutMs);
        QVERIFY2(removal.result().contains("late.txt"), qPrintable(removal.result()));
        QVERIFY(QFile::exists(topic.path + "/late.txt"));
        QVERIFY(je::runGitWorker(reader, command).ok);
    }

    void changingBranchesAtTheSameCommitKeepsTheFolder() {
        const WithWorktrees work;
        work.init();
        work.add("topic");
        const auto before = work.worktree("topic");
        work.repo.git({"-C", before.path, "checkout", "-q", "-b", "new-topic"});
        QCOMPARE(work.head("new-topic"), before.head);
        QVERIFY(!je::removeWorktree(work.repo.context(), before, false).isEmpty());
        QVERIFY(!je::removeWorktree(work.repo.context(), before, true).isEmpty());
        QCOMPARE(work.worktree("new-topic").path, before.path);
        QVERIFY(QDir(before.path).exists());
    }

    void refreshAfterAnIgnoredFileChanges() {
        const WithWorktrees work;
        work.init();
        work.add("topic");
        work.commit("topic", "done.py");
        work.merge("topic");
        work.write("topic", ".env", "TOKEN=1");
        je::GitRepository repository;
        repository.setProjectRoot(work.repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        je::WorktreeCleanupDialog dialog(&repository, {je::parseWorktrees(work.repo.git(je::worktreeListArguments())), {}});
        dialog.show();
        auto* list = dialog.findChild<QTreeWidget*>("cleanupList");
        auto* remove = dialog.findChild<QPushButton*>("cleanupRemove");
        QTRY_VERIFY_WITH_TIMEOUT(remove->isEnabled(), kTimeoutMs);
        QCOMPARE(list->topLevelItem(0)->childCount(), 0);
        QSignalSpy completed(&dialog, &je::WorktreeCleanupDialog::removed);
        work.write("topic", ".env", "TOKEN=2");
        remove->click();
        QVERIFY(completed.wait(kTimeoutMs));
        QVERIFY(QFile::exists(work.folder("topic") + "/.env"));
        QVERIFY(QFile::exists(work.folder("topic") + "/done.py"));
        QVERIFY(!remove->isEnabled());
        auto* refresh = dialog.findChild<QPushButton*>("cleanupRefresh");
        QVERIFY(refresh && refresh->isEnabled());
        work.add("z-next");
        work.commit("z-next", "next.py");
        work.merge("z-next");
        refresh->click();
        QVERIFY(!refresh->isEnabled() && !remove->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), kTimeoutMs);
        QCOMPARE(list->topLevelItemCount(), 2);
        auto* row = list->topLevelItem(0);
        QCOMPARE(row->text(1), QString("topic"));
        QCOMPARE(list->topLevelItem(1)->text(1), QString("z-next"));
        QCOMPARE(list->topLevelItem(1)->checkState(0), Qt::Unchecked);
        QVERIFY(!remove->isEnabled());
        QCOMPARE(row->child(0)->text(0), QString(".env"));
        QCOMPARE(row->checkState(0), Qt::Unchecked);
        row->setCheckState(0, Qt::Checked);
        QFile unique(work.folder("topic") + "/.env");
        const auto previousTime = QFileInfo(unique).lastModified();
        work.write("topic", ".env", "TOKEN=3");
        QVERIFY(unique.open(QIODevice::ReadWrite));
        QVERIFY(unique.setFileTime(previousTime, QFile::FileModificationTime));
        unique.close();
        remove->click();
        QVERIFY(completed.wait(kTimeoutMs));
        QVERIFY(QFile::exists(work.folder("topic") + "/.env"));
        refresh->click();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), kTimeoutMs);
        list->topLevelItem(0)->setCheckState(0, Qt::Checked);
        remove->click();
        QVERIFY(completed.wait(kTimeoutMs));
        QVERIFY(!QDir(work.folder("topic")).exists());
        QVERIFY(QDir(work.folder("z-next")).exists());
    }

    void newlyStartedAgentKeepsItsWorktree() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo::exists(python)) {
            QSKIP("needs a test interpreter (JEDITOR_TEST_PYTHON)");
        }
        const WithWorktrees work;
        work.init();
        work.add("topic");
        work.commit("topic", "done.py");
        work.merge("topic");
        je::GitRepository repository;
        repository.setProjectRoot(work.repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        je::WorktreeCleanupDialog dialog(&repository, {je::parseWorktrees(work.repo.git(je::worktreeListArguments())), {}});
        dialog.show();
        auto* remove = dialog.findChild<QPushButton*>("cleanupRemove");
        QTRY_VERIFY_WITH_TIMEOUT(remove->isEnabled(), kTimeoutMs);
        work.repo.write("codex.py", "import sys\nprint('ready', flush=True)\nsys.stdin.read()\n");
        QProcess agent;
        agent.setWorkingDirectory(work.folder("topic"));
        agent.start(python, {work.repo.dir.filePath("codex.py")});
        QVERIFY(agent.waitForReadyRead(kTimeoutMs));
        QSignalSpy completed(&dialog, &je::WorktreeCleanupDialog::removed);
        remove->click();
        const bool notified = completed.wait(kTimeoutMs);
        agent.closeWriteChannel();
        QVERIFY(agent.waitForFinished(kTimeoutMs));
        QVERIFY(notified);
        QVERIFY(QFile::exists(work.folder("topic") + "/done.py"));
        QVERIFY(QFile::exists(work.folder("topic") + "/.git"));
        const auto* status = dialog.findChild<QLabel*>("cleanupStatus");
        QVERIFY2(status->text().contains("In use by an editor or agent"), qPrintable(status->text()));
        auto* row = dialog.findChild<QTreeWidget*>("cleanupList")->topLevelItem(0);
        QCOMPARE(row->text(2), QString("In use by an editor or agent"));
        QVERIFY(!(row->flags() & Qt::ItemIsUserCheckable));
        QVERIFY(!remove->isEnabled());
        QVERIFY(!status->text().contains("Removed 0"));
    }

    void branchCheckedOutElsewhereSurvivesCleanup() {
        const WithWorktrees work;
        work.init();
        work.add("topic");
        const auto topic = work.worktree("topic");
        QCOMPARE(je::removeWorktree(work.repo.context(), topic, false), QString());
        work.repo.git({"worktree", "add", "-q", work.folder("elsewhere"), "topic"});
        QVERIFY(!je::deleteFinishedBranch(work.repo.context(), topic.branch, topic.head).isEmpty());
        QCOMPARE(work.head("topic"), topic.head);
        QCOMPARE(work.worktree("topic").path, work.folder("elsewhere"));
    }

    void cleanupRejectsAMovedBase() {
        const WithWorktrees work;
        work.init();
        const auto start = work.head("main");
        work.add("topic");
        work.commit("topic", "feature.py");
        work.merge("topic");
        const auto topic = work.worktree("topic");
        const auto reviewed = work.judge("topic");
        QCOMPARE(reviewed.state, State::Finished);
        QCOMPARE(reviewed.base, QString("main"));
        work.repo.git({"checkout", "-q", "--detach"});
        work.repo.git({"branch", "-f", "main", start});
        QVERIFY(!je::removeWorktree(work.repo.context(), topic, false, &reviewed).isEmpty());
        QVERIFY(QFile::exists(topic.path + "/feature.py"));
    }

    void aNewEditorWindowKeepsTheWorktree() {
        const WithWorktrees work;
        work.init();
        work.add("topic");
        work.commit("topic", "pkg/done.py");
        work.merge("topic");
        const auto topic = work.worktree("topic");
        const auto reviewed = work.judge("topic");
        QCOMPARE(reviewed.state, State::Finished);
        QFileSystemWatcher watcher;
        je::ProjectInstance window(QDir(je::configDirectory()).filePath("instances"), &watcher);
        window.claim(topic.path + "/pkg");
        QVERIFY(window.isClaimed());
        QSignalSpy requests(&window, &je::ProjectInstance::requested);
        const auto git = work.repo.context();
        const auto result = je::removeWorktree(git, topic, false, &reviewed);
        QVERIFY(!result.isEmpty());
        QVERIFY(!je::removeWorktree(git, topic, false).isEmpty());
        QVERIFY(!je::removeWorktree(git, topic, true).isEmpty());
        QVERIFY(QFile::exists(topic.path + "/pkg/done.py"));
        QCOMPARE(work.judge("topic", {}, je::activeWorktreeFolders(git.root)).state, State::InUse);
        QCOMPARE(requests.size(), 0);
        window.claim({});
        QCOMPARE(je::removeWorktree(git, topic, false, &reviewed), QString());
        QVERIFY(!QDir(topic.path).exists());
    }

    void finishedWorktreesAreRemovedTogether() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("needs a test interpreter (JEDITOR_TEST_PYTHON)");
        }
        const WithWorktrees work;
        QTemporaryDir tools;
        prepareRequests(work, tools);
        const je::RequestClient client{je::Forge::GitHub, {python, tools.filePath("gh_fake.py")}};

        je::GitRepository repository;
        repository.setProjectRoot(work.repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        QTemporaryDir checkpoints;
        je::GitWorktreesDialog overview(nullptr, &repository, {{}, {}, checkpoints.path(), nullptr, {}, client});
        overview.setAttribute(Qt::WA_DeleteOnClose, false);
        overview.show();
        auto* worktrees = overview.findChild<QTreeWidget*>();
        constexpr int kRequest = 7;
        const auto shown = [worktrees](const QString& branch) {
            const auto rows = worktrees->findItems(branch, Qt::MatchExactly, 1);
            return rows.isEmpty() ? QString() : rows.first()->text(kRequest);
        };
        QTRY_COMPARE_WITH_TIMEOUT(shown("open"), QString("#4 open, checks failed"), kTimeoutMs);
        QCOMPARE(shown("done"), QString("#2 merged"));
        QCOMPARE(shown("onward"), QString("#5 merged, but has later commits"));
        QCOMPARE(shown("main"), QString());
        QVERIFY(!worktrees->isColumnHidden(kRequest));

        je::WorktreeCleanupDialog dialog(&repository, {je::parseWorktrees(work.repo.git(je::worktreeListArguments())), client});
        dialog.show();
        auto* list = dialog.findChild<QTreeWidget*>("cleanupList");
        auto* remove = dialog.findChild<QPushButton*>("cleanupRemove");
        QTRY_VERIFY_WITH_TIMEOUT(remove->isEnabled(), kTimeoutMs);
        QCOMPARE(list->topLevelItemCount(), 4);
        // 做完的排前面；有別處沒有的檔案時不預先勾 / Finished ones first, and one with files found nowhere else is not ticked.
        QCOMPARE(list->topLevelItem(0)->text(1), QString("done"));
        QCOMPARE(list->topLevelItem(0)->checkState(0), Qt::Checked);
        QCOMPARE(list->topLevelItem(1)->text(1), QString("secret"));
        QCOMPARE(list->topLevelItem(1)->checkState(0), Qt::Unchecked);
        QCOMPARE(list->topLevelItem(1)->child(0)->text(0), QString(".env"));
        const auto open = list->findItems("open", Qt::MatchExactly, 1);
        QCOMPARE(open.size(), 1);
        QCOMPARE(open.first()->text(2), QString("#4 open, checks failed"));
        QVERIFY(!(open.first()->flags() & Qt::ItemIsUserCheckable));
        const auto onward = list->findItems("onward", Qt::MatchExactly, 1);
        QCOMPARE(onward.size(), 1);
        QCOMPARE(onward.first()->text(2), QString("#5 merged, but has later commits"));
        QVERIFY2(remove->text().startsWith("Remove 1 Worktree"), qPrintable(remove->text()));
        QSignalSpy removed(&dialog, &je::WorktreeCleanupDialog::removed);
        QSignalSpy log(&repository, &je::GitRepository::log);
        const QString commit = work.head("done").left(8);
        remove->click();
        QVERIFY(removed.wait(kTimeoutMs));
        const auto* status = dialog.findChild<QLabel*>("cleanupStatus");
        QVERIFY(status);
        QVERIFY2(!QDir(work.folder("done")).exists(), qPrintable(status->text()));
        QVERIFY(QDir(work.folder("secret")).exists() && QDir(work.folder("open")).exists());
        const QByteArray branches = work.repo.git({"branch"});
        QVERIFY(!branches.contains("done") && branches.contains("secret") && branches.contains("open"));
        QCOMPARE(list->topLevelItemCount(), 3);
        QVERIFY(!remove->isEnabled());
        QVERIFY(std::any_of(log.cbegin(), log.cend(), [&commit](const QList<QVariant>& entry) { return entry.first().toString().contains(commit); }));

        // 不勾就留著分支 / Without the tick the branch stays.
        dialog.findChild<QCheckBox*>("cleanupBranches")->setChecked(false);
        QCOMPARE(list->topLevelItem(0)->text(1), QString("secret"));
        list->topLevelItem(0)->setCheckState(0, Qt::Checked);
        remove->click();
        QVERIFY(removed.wait(kTimeoutMs));
        QVERIFY2(!QDir(work.folder("secret")).exists(), qPrintable(status->text()));
        QVERIFY(work.repo.git({"branch"}).contains("secret"));
    }
};

QTEST_MAIN(TestWorktreeCleanup)
#include "test_worktree_cleanup.moc"
