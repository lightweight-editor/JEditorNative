#include "GitFixture.h"

#include "core/GitParse.h"
#include "core/GitRepository.h"
#include "core/GitWorktrees.h"
#include "core/Review.h"
#include "core/WorktreeOverview.h"
#include "ui/CommitPanel.h"
#include "ui/AgentMonitor.h"
#include "ui/GitWorktreeDialogs.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDialogButtonBox>
#include <QFileSystemWatcher>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalSpy>
#include <QTextDocumentFragment>
#include <QTimer>
#include <QTreeView>
#include <QTreeWidget>

namespace {

constexpr int kTimeoutMs = 20000;

QPushButton* button(const QWidget* window, const QString& text) {
    for (QPushButton* candidate : window->findChildren<QPushButton*>()) {
        if (candidate->text() == text) {
            return candidate;
        }
    }
    return nullptr;
}

/// 下一個強制回應視窗出現時處理它 / Deal with the next modal window when it appears.
void whenModal(QObject* context, const std::function<bool(QWidget*)>& handle) {
    auto* timer = new QTimer(context);
    QObject::connect(timer, &QTimer::timeout, context, [timer, handle] {
        QWidget* window = QApplication::activeModalWidget();
        if (window && handle(window)) {
            timer->stop();
        }
    });
    timer->start(20);
}

void answerQuestion(QObject* context, QString* text) {
    whenModal(context, [text](QWidget* window) {
        auto* box = qobject_cast<QMessageBox*>(window);
        if (box) {
            *text = box->text();
            box->button(QMessageBox::Yes)->click();
        }
        return box != nullptr;
    });
}

QTreeWidgetItem* rowOf(QTreeWidget* list, const QString& text, int column) {
    const auto found = list->findItems(text, Qt::MatchExactly, column);
    return found.isEmpty() ? nullptr : found.first();
}

/// 有一個 submodule 的倉庫 / A repository with one submodule.
struct WithSubmodule {
    TestRepo library;
    TestRepo repo;

    void init() const {
        library.init();
        repo.init();
        repo.git({"-c", "protocol.file.allow=always", "submodule", "--quiet", "add", QDir(library.dir.path()).absolutePath(), "libs/sub lib"});
        repo.git({"commit", "-am", "submodule"});
    }
    QString inside() const { return repo.dir.filePath("libs/sub lib"); }
    void commitInside() const {
        repo.git({"-C", inside(), "-c", "user.name=T", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false", "commit",
                  "--allow-empty", "-m", "moved"});
    }
};

}  // namespace

class TestGitWorktrees : public QObject {
    Q_OBJECT

    QTemporaryDir checkpoints_;

private slots:
    void worktreesAreParsed() {
        const auto list = je::parseWorktrees("worktree C:/work/my repo\nHEAD aaaa\nbranch refs/heads/feature/x\n\n"
                                             "worktree C:/work/side\nHEAD bbbb\ndetached\nlocked on a disk\n\n"
                                             "worktree C:/work/gone\nHEAD cccc\nbranch refs/heads/old\nprunable gitdir file points to non-existent location\n\n");
        QCOMPARE(list.size(), 3);
        QCOMPARE(list[0].path, QString("C:/work/my repo"));
        QCOMPARE(list[0].branch, QString("feature/x"));
        QVERIFY(list[0].main && !list[1].main);
        QVERIFY(list[1].branch.isEmpty() && list[1].locked);
        QCOMPARE(list[1].lockReason, QString("on a disk"));
        QVERIFY(list[2].missing);
        QVERIFY(je::parseWorktrees("HEAD aaaa\n").isEmpty());
        QVERIFY(je::parseWorktrees("worktree C:/bare.git\nbare\n").first().bare);
    }

    void worktreeCommandsKeepValuesApartFromOptions() {
        QCOMPARE(je::addWorktreeArguments({"C:/a/-x", "topic", {}}), QStringList({"worktree", "add", "--", "C:/a/-x", "topic"}));
        QCOMPARE(je::addWorktreeArguments({"C:/a/b", "topic", "origin/main"}),
                 QStringList({"worktree", "add", "-b", "topic", "--", "C:/a/b", "origin/main"}));
        QVERIFY(je::addWorktreeArguments({"C:/a/b", "-f", {}}).isEmpty());
        QVERIFY(je::addWorktreeArguments({"C:/a/b", "topic", "--force"}).isEmpty());
        QVERIFY(je::addWorktreeArguments({" ", "topic", {}}).isEmpty());
        je::GitWorktree worktree;
        worktree.path = "C:/a/b";
        QCOMPARE(je::removeWorktreeArguments(worktree, false), QStringList({"worktree", "remove", "--", "C:/a/b"}));
        QCOMPARE(je::removeWorktreeArguments(worktree, true), QStringList({"worktree", "remove", "--force", "--", "C:/a/b"}));
        worktree.missing = true;
        QCOMPARE(je::removeWorktreeArguments(worktree, true), QStringList({"worktree", "prune"}));
        QCOMPARE(je::suggestedWorktreePath("C:/work/repo/", "feature/x y"), QString("C:/work/repo-feature-x-y"));
        QCOMPARE(je::suggestedWorktreePath("C:/work/repo", {}), QString("C:/work/repo"));
    }

    void submodulesAreParsed() {
        const auto list = je::parseSubmodules(" aaaa libs/one (heads/main)\n+bbbb libs/two (x) (v1.0-2-gbbbb)\r\n-cccc libs/three\nUdddd libs/four (heads/x)\n\n");
        QCOMPARE(list.size(), 4);
        QVERIFY(list[0].state == je::SubmoduleState::Current && list[1].state == je::SubmoduleState::Moved);
        QVERIFY(list[2].state == je::SubmoduleState::NotCloned && list[3].state == je::SubmoduleState::Conflicted);
        QCOMPARE(list[1].path, QString("libs/two (x)"));
        QCOMPARE(list[1].description, QString("v1.0-2-gbbbb"));
        QCOMPARE(list[2].path, QString("libs/three"));
        QCOMPARE(je::updateSubmodulesArguments({}), QStringList({"submodule", "update", "--init", "--recursive"}));
        QCOMPARE(je::updateSubmodulesArguments({"-x"}), QStringList({"submodule", "update", "--init", "--recursive", "--", "-x"}));
    }

    void aWorktreeIsCreatedOpenedAndRemoved() {
        TestRepo repo;
        repo.init();
        repo.git({"branch", "ready"});
        je::GitRepository repository;
        repository.setProjectRoot(repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        QStringList opened;
        auto* dialog = new je::GitWorktreesDialog(nullptr, &repository, {[&opened](const QString& path) { opened.append(path); }, {}, checkpoints_.path()});
        const QPointer<QDialog> guard(dialog);
        dialog->show();
        auto* list = dialog->findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 1, kTimeoutMs);
        QVERIFY(!button(dialog, "Remove…")->isEnabled() && !button(dialog, "Open")->isEnabled());
        QTemporaryDir parent;
        const QString folder = QDir(parent.path()).filePath("side tree");
        whenModal(dialog, [folder](QWidget* window) {
            if (window->objectName() != "newWorktreeDialog") {
                return false;
            }
            auto* branch = window->findChild<QComboBox*>("worktreeBranch");
            auto* path = window->findChild<QLineEdit*>("worktreePath");
            auto* ok = window->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            // main 已經簽出，不在清單裡；選既有分支時不用選起點 / main is checked out, so it is not offered; an existing
            // branch needs no starting point.
            if (branch->findText("main") < 0 && branch->findText("ready") >= 0 && !ok->isEnabled()) {
                branch->setCurrentText("ready");
                const bool existing = !window->findChild<QComboBox*>("worktreeStart")->isEnabled() && path->text().endsWith("-ready");
                branch->setCurrentText("topic/one");
                path->setText(folder);
                existing && ok->isEnabled() ? ok->click() : static_cast<QDialog*>(window)->reject();
            } else {
                static_cast<QDialog*>(window)->reject();
            }
            return true;
        });
        button(dialog, "New Worktree…")->click();
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, kTimeoutMs);
        QCOMPARE(QDir::cleanPath(opened.first()), QDir::cleanPath(folder));
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 2, kTimeoutMs);
        worktreeWorksAsAProject(folder);
        QFile extra(QDir(folder).filePath("notes.txt"));
        QVERIFY(extra.open(QIODevice::WriteOnly));
        extra.close();
        list->setCurrentItem(rowOf(list, "topic/one", 1));
        QTRY_VERIFY(button(dialog, "Remove…")->isEnabled());
        QString question;
        answerQuestion(dialog, &question);
        button(dialog, "Remove…")->click();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 1, kTimeoutMs);
        QVERIFY2(question.contains("not committed"), qPrintable(question));
        QVERIFY(!QDir(folder).exists());
        QVERIFY(repo.git({"branch"}).contains("topic/one"));
        // 換專案時對話框自己關掉 / The dialog closes itself when the project changes.
        repository.setProjectRoot({});
        QTRY_VERIFY(!guard);
    }

    /// 代理在另一個工作樹裡工作：已提交的也算沒看過，看完之後只剩新的
    /// An agent works in another worktree: what it committed counts as unseen too, and after a review only new work is left.
    void theOverviewKnowsWhatIsLeftToReview() {
        TestRepo repo;
        repo.init();
        repo.git({"checkout", "--", "."});
        QTemporaryDir parent;
        const QString linked = QDir(parent.path()).filePath("agent");
        repo.git({"worktree", "add", "-b", "topic", linked});
        const auto write = [&linked](const char* name, const QByteArray& text) {
            QFile file(QDir(linked).filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(text);
        };
        const auto read = [this](const QString& folder) { return je::readWorktreeState(je::checkpointContext(folder), checkpoints_.path()); };
        QCOMPARE(read(linked).changes, 0);
        QCOMPARE(read(linked).tests, std::nullopt);
        write("one.py", "a = 1\n");
        repo.git({"-C", linked, "add", "."});
        repo.git({"-C", linked, "-c", "user.name=T", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false", "commit", "-m", "agent"});
        write("two.py", "b = 2\n");
        je::WorktreeState state = read(linked);
        QVERIFY2(state.error.isEmpty(), qPrintable(state.error));
        QCOMPARE(state.unseen, 2);
        QVERIFY(state.changed.isValid() && state.changed.secsTo(QDateTime::currentDateTimeUtc()) < 60);
        QCOMPARE(read(repo.dir.path()).changes, 0);

        const je::CheckpointStore store = je::openCheckpointStore(je::checkpointContext(linked), checkpoints_.path(), nullptr);
        const je::Review review = je::readReview(store, {});
        QCOMPARE(review.fork->branch, QString("main"));
        QVERIFY(je::finishReview(store, review.to));
        QCOMPARE(read(linked).unseen, 0);
        // 看完之後，還沒提交的檔案仍然算最後的變動 / After the review a file that is not committed still counts as the last change.
        QCOMPARE(read(linked).changed, state.changed);
        QVERIFY(je::saveTestRecord(store, {"pytest", 3, 1, state.changed.addSecs(5)}));
        state = read(linked);
        QVERIFY(state.tests && state.tests->failed == 1 && state.tests->passed == 3 && !state.testsAreOld());
        QVERIFY(je::saveTestRecord(store, {"pytest", 4, 0, state.changed.addSecs(-5)}));
        QVERIFY(read(linked).testsAreOld());
        QCOMPARE(read(linked).progress, std::nullopt);
        QVERIFY(je::saveProgressNote(store, {"Added two\n  modules", true, QDateTime::currentDateTimeUtc()}));
        // 都看過了，不用再請人審查 / Everything was seen, so nobody is asked to review.
        QVERIFY(!read(linked).waitsForReview());
        write("two.py", "b = 3\n");
        QCOMPARE(read(linked).unseen, 1);
        QVERIFY(read(linked).waitsForReview());

        je::GitRepository repository;
        repository.setProjectRoot(repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        QStringList reviewed;
        QFileSystemWatcher watcher;
        je::AgentMonitor agents(checkpoints_.filePath("agents"), &watcher);
        je::GitWorktreesDialog dialog(nullptr, &repository, {{}, [&reviewed](const QString& path) { reviewed.append(path); }, checkpoints_.path(), &agents});
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* list = dialog.findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 2, kTimeoutMs);
        QTreeWidgetItem* row = rowOf(list, "topic", 1);
        QVERIFY(row != nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(row->text(4), QString("1"), kTimeoutMs);
        QCOMPARE(row->text(5), QString("just now"));
        // 欄寬有限，文字可能省略，完整的在提示裡 / The column is narrow and may elide the text, but the tooltip has all of it.
        QVERIFY(row->text(3).startsWith("Ready: "));
        QCOMPARE(QTextDocumentFragment::fromHtml(row->toolTip(3)).toPlainText(), QString("Ready: Added two modules (just now)"));
        QCOMPARE(rowOf(list, "main", 1)->text(3), QString());
        QCOMPARE(row->text(6), QString("4 passed, before the last change"));
        QTRY_COMPARE_WITH_TIMEOUT(rowOf(list, "main", 1)->text(4), QString("0"), kTimeoutMs);
        QCOMPARE(rowOf(list, "main", 1)->text(6), QString("Not run"));
        // 代理的狀態一變就更新，不等下一輪 / An agent's state shows at once, not with the next round.
        QCOMPARE(row->text(2), QString());
        const QByteArray event = QStringLiteral(R"({"session_id":"a","cwd":"%1","hook_event_name":"PermissionRequest","tool_name":"Bash"})").arg(QDir(linked).absolutePath()).toUtf8();
        QVERIFY(je::recordAgentEvent(agents.folder(), event, "Claude Code", {}));
        QTRY_COMPARE(row->text(2), QString("Claude Code needs you"));
        QCOMPARE(rowOf(list, "main", 1)->text(2), QString());
        list->setCurrentItem(row);
        button(&dialog, "Review")->click();
        QCOMPARE(reviewed.size(), 1);
        QCOMPARE(QDir(reviewed.first()), QDir(linked));
    }

    void submodulesShowTheirStateAndUpdate() {
        WithSubmodule project;
        project.init();
        project.commitInside();
        je::GitRepository repository;
        repository.setProjectRoot(project.repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        QStringList opened;
        je::GitSubmodulesDialog* dialog = new je::GitSubmodulesDialog(nullptr, &repository, [&opened](const QString& path) { opened.append(path); });
        dialog->show();
        auto* list = dialog->findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 1, kTimeoutMs);
        QCOMPARE(list->topLevelItem(0)->text(0), QString("libs/sub lib"));
        QCOMPARE(list->topLevelItem(0)->text(2), QString("On another commit"));
        button(dialog, "Open")->click();
        QCOMPARE(opened, QStringList{repository.absolutePath("libs/sub lib")});
        button(dialog, "Update")->click();
        QTRY_VERIFY_WITH_TIMEOUT(list->topLevelItemCount() == 1 && list->topLevelItem(0)->text(2) == "Up to date", kTimeoutMs);
        QFile file(QDir(project.inside()).filePath("other.txt"));
        QVERIFY(file.open(QIODevice::Append));
        file.write("more\n");
        file.close();
        button(dialog, "Update All")->click();
        QTRY_VERIFY_WITH_TIMEOUT(list->topLevelItem(0) && list->topLevelItem(0)->text(2) == "Up to date, with uncommitted changes", kTimeoutMs);
        delete dialog;
    }

    void theCommitListHasASubmoduleOnlyWhenItsCommitChanged() {
        WithSubmodule project;
        project.init();
        project.repo.git({"checkout", "--", "."});
        QFile file(QDir(project.inside()).filePath("other.txt"));
        QVERIFY(file.open(QIODevice::Append));
        file.write("more\n");
        file.close();
        QVERIFY(je::readGitSnapshot(project.repo.context()).status.files.isEmpty());
        project.commitInside();
        const auto files = je::readGitSnapshot(project.repo.context()).status.files;
        QCOMPARE(files.size(), 1);
        QVERIFY(files.first().submodule);
        QCOMPARE(files.first().path, QString("libs/sub lib"));
        QVERIFY(!je::parseGitStatus(QByteArray("1 .M N... 100644 100644 100644 a b src/main.py") + '\0').files.first().submodule);
    }

    // 還原 submodule 要連資料夾一起回到記錄的提交；裡面有沒提交的修改時留著
    // Rolling back a submodule also moves its folder to the recorded commit and keeps uncommitted edits inside it.
    void rollbackMovesTheSubmoduleBack() {
        WithSubmodule project;
        project.init();
        project.repo.git({"checkout", "--", "."});
        const QByteArray recorded = project.repo.git({"rev-parse", "HEAD:libs/sub lib"}).trimmed();
        project.commitInside();
        project.repo.write("libs/sub lib/example.txt", "edited\n");
        je::GitRepository repository;
        je::CommitPanel panel(&repository);
        panel.show();
        repository.setProjectRoot(project.repo.dir.path());
        auto* tree = panel.findChild<QTreeView*>("commitChanges");
        const auto row = [tree] {
            const auto found = tree->model()->match(tree->model()->index(0, 0), Qt::DisplayRole, "sub lib", 1, Qt::MatchContains | Qt::MatchRecursive);
            return found.value(0);
        };
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus() && row().isValid(), kTimeoutMs);
        tree->setCurrentIndex(row());
        QString question;
        answerQuestion(&panel, &question);
        QTimer popup;
        connect(&popup, &QTimer::timeout, &popup, [&popup] {
            if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                popup.stop();
                for (QAction* action : menu->actions()) {
                    if (action->text() == "Rollback…") {
                        menu->close();
                        action->trigger();
                        return;
                    }
                }
            }
        });
        popup.start(20);
        emit tree->customContextMenuRequested(tree->visualRect(row()).center());
        QTRY_COMPARE_WITH_TIMEOUT(project.repo.git({"-C", project.inside(), "rev-parse", "HEAD"}).trimmed(), recorded, kTimeoutMs);
        QVERIFY(!question.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(repository.status().files.isEmpty(), kTimeoutMs);
        QFile edited(QDir(project.inside()).filePath("example.txt"));
        QVERIFY(edited.open(QIODevice::ReadOnly));
        QCOMPARE(edited.readAll(), QByteArray("edited\n"));
    }

private:
    // 連結的工作樹裡 .git 是檔案，狀態與進行中的操作都要讀得到
    // In a linked worktree .git is a file; the status and an operation in progress must still be read.
    void worktreeWorksAsAProject(const QString& folder) {
        je::GitRepository linked;
        linked.setProjectRoot(folder);
        QTRY_VERIFY_WITH_TIMEOUT(linked.hasStatus(), kTimeoutMs);
        QCOMPARE(linked.status().branch, QString("topic/one"));
        QVERIFY2(linked.gitDir().contains("/worktrees/"), qPrintable(linked.gitDir()));
        QFile marker(QDir(linked.gitDir()).filePath("MERGE_HEAD"));
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.write(linked.status().headOid.toLatin1() + "\n");
        marker.close();
        linked.scheduleRefresh();
        QTRY_VERIFY_WITH_TIMEOUT(linked.operation() == je::GitOperation::Merge, kTimeoutMs);
        QVERIFY(marker.remove());
    }
};

QTEST_MAIN(TestGitWorktrees)
#include "test_git_worktrees.moc"
