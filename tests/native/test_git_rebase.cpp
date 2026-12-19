#include "core/GitRebase.h"
#include "ui/InteractiveRebaseDialog.h"

#include <QDialogButtonBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTreeWidget>

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

namespace {

constexpr int kGitTimeoutMs = 30000;

QByteArray git(const QString& directory, const QStringList& arguments, bool* ok = nullptr) {
    QProcess process;
    process.setWorkingDirectory(directory);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("GIT_EDITOR"), QStringLiteral("true"));
    process.setProcessEnvironment(environment);
    process.start(QStringLiteral("git"), arguments);
    const bool finished = process.waitForFinished(kGitTimeoutMs) && process.exitCode() == 0;
    if (ok != nullptr) {
        *ok = finished;
    }
    return process.readAllStandardOutput();
}

void writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
}

je::RebaseEntry entry(const QString& hash, je::RebaseAction action, const QString& message = {}) {
    je::RebaseEntry result;
    result.hash = hash;
    result.shortHash = hash;
    result.message = message.isEmpty() ? QStringLiteral("subject %1\n\nbody %1").arg(hash) : message;
    result.subject = result.message.section(u'\n', 0, 0);
    result.action = action;
    return result;
}

QStringList commands(const QString& todo) {
    QStringList result;
    for (const je::RebaseTodoLine& line : je::parseRebaseTodo(todo)) {
        result.append(line.command + u' ' + line.argument.section(u' ', 0, 0));
    }
    return result;
}

}  // namespace

class TestGitRebase : public QObject {
    Q_OBJECT

    // 測試自己建立的暫存倉庫：每個提交新增或改寫一個檔案 / A temporary repository the test creates.
    struct Repository {
        std::unique_ptr<QTemporaryDir> dir = std::make_unique<QTemporaryDir>();
        QString root() const { return dir->path(); }

        void commit(const QString& file, const QByteArray& content, const QString& message) {
            writeFile(QDir(root()).filePath(file), content);
            bool ok = false;
            git(root(), {"add", "--", file}, &ok);
            QVERIFY(ok);
            git(root(), {"commit", "-q", "-m", message}, &ok);
            QVERIFY(ok);
        }

        QString head(const QString& revision = QStringLiteral("HEAD")) const {
            return QString::fromLatin1(git(root(), {"rev-parse", revision})).trimmed();
        }

        QStringList messages() const {
            const QString log = QString::fromUtf8(git(root(), {"log", "--reverse", "--format=%B%x1e"}));
            QStringList result;
            for (const QString& record : log.split(QChar(0x1e), Qt::SkipEmptyParts)) {
                if (!record.trimmed().isEmpty()) {
                    result.append(record.trimmed());
                }
            }
            return result;
        }

        je::GitContext context() const {
            QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
            environment.insert(QStringLiteral("GIT_EDITOR"), QStringLiteral("true"));
            environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
            const QString gitDir = QString::fromLocal8Bit(git(root(), {"rev-parse", "--absolute-git-dir"})).trimmed();
            return {QStringLiteral("git"), root(), gitDir, environment, std::make_shared<std::atomic_bool>(false)};
        }
    };

    static void initRepository(Repository& repository) {
        bool ok = false;
        git(repository.root(), {"init", "-q", "-b", "main"}, &ok);
        QVERIFY(ok);
        for (const auto& [key, value] : {std::pair{"user.name", "Test"}, std::pair{"user.email", "test@example.invalid"},
                                         std::pair{"commit.gpgsign", "false"}, std::pair{"core.autocrlf", "false"}}) {
            git(repository.root(), {"config", key, value}, &ok);
            QVERIFY(ok);
        }
    }

    static je::RebaseEntry* find(QList<je::RebaseEntry>& entries, const QString& subject) {
        for (je::RebaseEntry& item : entries) {
            if (item.subject == subject) {
                return &item;
            }
        }
        return nullptr;
    }

private slots:
    void rewordAndSquashBecomeExecLinesWithPreparedMessages() {
        using je::RebaseAction;
        QList<je::RebaseEntry> plan{entry("a", RebaseAction::Pick), entry("b", RebaseAction::Reword),
                                    entry("c", RebaseAction::Squash), entry("d", RebaseAction::Drop),
                                    entry("e", RebaseAction::Fixup), entry("f", RebaseAction::Edit),
                                    entry("g", RebaseAction::Fixup)};
        plan[1].newMessage = QStringLiteral("renamed b");
        const je::RebaseScript script = je::buildRebaseScript(plan);
        QCOMPARE(commands(script.todo), QStringList({"pick a", "pick b", "fixup c", "drop d", "fixup e", "exec git",
                                                     "edit f", "fixup g"}));
        // 一組 squash 的開頭若改過訊息，以它為合併後的訊息 / An edited head message is the combined commit's message.
        QCOMPARE(script.messages, QStringList({"renamed b\n"}));
        QVERIFY(script.todo.contains(QStringLiteral("git rev-parse --git-path jeditor-rebase/message-1")));

        plan[1].action = RebaseAction::Pick;
        plan[1].newMessage.clear();
        QCOMPARE(je::buildRebaseScript(plan).messages,
                 QStringList({"subject b\n\nbody b\n\nsubject c\n\nbody c\n"}));
        // 只有 fixup 的一組沿用開頭的訊息，不需要 exec / A group of fixups only keeps the head's message: no exec.
        plan[2].action = RebaseAction::Fixup;
        QVERIFY(je::buildRebaseScript(plan).messages.isEmpty());
        QVERIFY(!je::buildRebaseScript(plan).todo.contains(QStringLiteral("exec")));
    }

    void validationAndPresets() {
        using je::RebaseAction;
        QList<je::RebaseEntry> plan{entry("a", RebaseAction::Drop), entry("b", RebaseAction::Squash)};
        QVERIFY(!je::validateRebasePlan(plan).isEmpty());
        plan[0].action = RebaseAction::Pick;
        QVERIFY(je::validateRebasePlan(plan).isEmpty());
        plan[0].action = RebaseAction::Reword;
        plan[0].newMessage = QStringLiteral("  ");
        QVERIFY(!je::validateRebasePlan(plan).isEmpty());

        const QList<je::RebaseEntry> original{entry("a", RebaseAction::Pick), entry("b", RebaseAction::Pick),
                                              entry("c", RebaseAction::Pick), entry("d", RebaseAction::Pick)};
        QVERIFY(je::isUnchangedRebasePlan(original, original));
        const auto squashed = je::presetRebasePlan(original, {"b", "d"}, RebaseAction::Squash);
        QCOMPARE(squashed.size(), 4);
        QCOMPARE(squashed[0].hash, QString("a"));
        QCOMPARE(squashed[1].hash, QString("b"));
        QCOMPARE(squashed[2].hash, QString("d"));
        QCOMPARE(squashed[2].action, RebaseAction::Squash);
        QCOMPARE(squashed[3].hash, QString("c"));
        QCOMPARE(squashed[3].action, RebaseAction::Pick);
        QVERIFY(!je::isUnchangedRebasePlan(squashed, original));
        const auto dropped = je::presetRebasePlan(original, {"c"}, RebaseAction::Drop);
        QCOMPARE(dropped[2].action, RebaseAction::Drop);
        QCOMPARE(je::rebaseGroupHead(squashed, 2), 1);
        QCOMPARE(je::rebaseGroupHead(squashed, 0), 0);
    }

    void parsesLogRecordsAndActions() {
        static const char raw[] = "1111\x1f" "11\x1f" "Ann\x1f" "100\x1f" "first\tline\n\nbody\x1f" "with separator\n\0"
                                  "2222\x1f" "22\x1f" "Bob\x1f" "200\x1f" "second\n\0";
        const QByteArray output(raw, sizeof(raw) - 1);
        const auto entries = je::parseRebaseLog(output);
        QCOMPARE(entries.size(), 2);
        QCOMPARE(entries[0].subject, QString("first\tline"));
        QCOMPARE(entries[0].message, QString("first\tline\n\nbody\x1fwith separator"));
        QCOMPARE(entries[1].author, QString("Bob"));
        QCOMPARE(entries[1].time, qint64(200));
        je::RebaseAction action = je::RebaseAction::Pick;
        QVERIFY(je::parseRebaseAction("s", &action));
        QCOMPARE(action, je::RebaseAction::Squash);
        QVERIFY(je::parseRebaseAction("reword", &action));
        QCOMPARE(action, je::RebaseAction::Reword);
        QVERIFY(!je::parseRebaseAction("merge", &action));
    }

    // 視窗：移動、改動作、編輯合併訊息、按鍵與開始 / The window: moving, actions, the combined message, keys and start.
    void dialogBuildsThePlan() {
        using je::RebaseAction;
        const QList<je::RebaseEntry> original{entry("a", RebaseAction::Pick), entry("b", RebaseAction::Pick),
                                              entry("c", RebaseAction::Pick)};
        je::InteractiveRebaseDialog dialog(nullptr, original, original);
        auto* list = dialog.findChild<QTreeWidget*>("rebaseCommits");
        auto* message = dialog.findChild<QPlainTextEdit*>("rebaseMessage");
        QVERIFY(list && message);
        list->setCurrentItem(list->topLevelItem(2));
        dialog.moveSelection(-1);
        QCOMPARE(dialog.plan()[1].hash, QString("c"));
        QVERIFY(list->topLevelItem(1)->isSelected());
        dialog.setSelectedAction(RebaseAction::Squash);
        QCOMPARE(dialog.plan()[1].action, RebaseAction::Squash);
        QVERIFY(!message->isReadOnly());
        QCOMPARE(message->toPlainText(), je::defaultSquashMessage(dialog.plan(), 0));
        message->setPlainText(QStringLiteral("combined"));
        QCOMPARE(dialog.plan()[0].newMessage, QString("combined"));
        list->setCurrentItem(list->topLevelItem(2));
        QTest::keyClick(list, Qt::Key_D);
        QCOMPARE(dialog.plan()[2].action, RebaseAction::Drop);
        QTest::keyClick(list, Qt::Key_Up, Qt::AltModifier);
        QCOMPARE(dialog.plan()[1].hash, QString("b"));

        QList<je::RebaseEntry> plan;
        connect(&dialog, &je::InteractiveRebaseDialog::startRequested, this,
                [&plan](const QList<je::RebaseEntry>& chosen) { plan = chosen; });
        auto* buttons = dialog.findChild<QDialogButtonBox*>();
        QVERIFY(buttons);
        for (QAbstractButton* button : buttons->buttons()) {
            if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole) {
                button->click();
            }
        }
        QCOMPARE(plan.size(), 3);
        QCOMPARE(je::buildRebaseScript(plan).messages, QStringList({"combined\n"}));
    }

    void initTestCase() {
        if (QStandardPaths::findExecutable(QStringLiteral("git")).isEmpty()) {
            QSKIP("git is not on PATH");
        }
    }

    // 重新排序、改訊息、squash 與 drop 一次完成，全程沒有編輯器 / Reorder, reword, squash and drop in one go, no editor.
    void rebaseRewritesHistoryWithoutAnEditor() {
        Repository repository;
        initRepository(repository);
        for (int i = 1; i <= 5; ++i) {
            repository.commit(QStringLiteral("f%1.txt").arg(i), QByteArray::number(i), QStringLiteral("c%1").arg(i));
        }
        const je::GitContext context = repository.context();
        const je::RebaseRange range = je::readRebaseRange(context, repository.head("HEAD~4"));
        QVERIFY2(range.error.isEmpty(), qPrintable(range.error));
        QCOMPARE(range.entries.size(), 4);
        QCOMPARE(range.entries.first().subject, QString("c2"));
        QVERIFY(!range.dirty && !range.hasMerges);
        QList<je::RebaseEntry> plan{range.entries[2], range.entries[0], range.entries[1], range.entries[3]};
        plan[0].action = je::RebaseAction::Reword;
        plan[0].newMessage = QStringLiteral("four renamed\n\nwith \"quotes\" and $(dollars)");
        plan[2].action = je::RebaseAction::Squash;
        plan[3].action = je::RebaseAction::Drop;
        const je::RebaseOutcome outcome = je::runInteractiveRebase(context, range.upstream, plan, false);
        QVERIFY2(outcome.ok, qPrintable(outcome.output));
        QVERIFY(!outcome.stopped);
        QCOMPARE(repository.messages(),
                 QStringList({"c1", "four renamed\n\nwith \"quotes\" and $(dollars)", "c2\n\nc3"}));
        QVERIFY(!QFileInfo::exists(QDir(repository.root()).filePath("f5.txt")));
        QVERIFY(!QFileInfo::exists(QDir(context.gitDir).filePath(QLatin1StringView(je::kRebaseFolder))));
    }

    // 衝突停下、解完以後在另一個 git 行程繼續，exec 仍找得到訊息檔
    // Stop at a conflict, resolve, continue in another git process: the exec line still finds its message file.
    void conflictStopsAndContinueAppliesTheNewMessage() {
        Repository repository;
        initRepository(repository);
        repository.commit("a.txt", "1\n", "c1");
        repository.commit("a.txt", "2\n", "c2");
        repository.commit("a.txt", "3\n", "c3");
        const je::GitContext context = repository.context();
        je::RebaseRange range = je::readRebaseRange(context, repository.head("HEAD~2"));
        QCOMPARE(range.entries.size(), 2);
        QList<je::RebaseEntry> plan{range.entries[1], range.entries[0]};
        plan[0].action = je::RebaseAction::Reword;
        plan[0].newMessage = QStringLiteral("three");
        je::RebaseOutcome outcome = je::runInteractiveRebase(context, range.upstream, plan, false);
        QVERIFY(outcome.stopped);
        QVERIFY(outcome.conflicts);
        QVERIFY2(outcome.stoppedAt.startsWith(QStringLiteral("pick ") + plan[0].hash), qPrintable(outcome.stoppedAt));
        for (const QByteArray& resolved : {QByteArray("3\n"), QByteArray("2\n")}) {
            writeFile(QDir(repository.root()).filePath("a.txt"), resolved);
            QVERIFY(je::runGitWorker(context, {"add", "a.txt"}).ok);
            const auto next = je::runGitWorker(context, {"rebase", "--continue"});
            outcome = je::readRebaseState(context, next.ok, next.error);
        }
        QVERIFY2(!outcome.stopped, qPrintable(outcome.output));
        QCOMPARE(repository.messages(), QStringList({"c1", "three", "c2"}));
    }

    void editStopsAndRootCommitsCanBeRewritten() {
        Repository repository;
        initRepository(repository);
        repository.commit("a.txt", "1\n", "first");
        repository.commit("b.txt", "2\n", "second");
        const je::GitContext context = repository.context();
        QString error;
        QCOMPARE(je::upstreamOfCommit(context, repository.head("HEAD~1"), &error), QString());
        QVERIFY(error.isEmpty());
        QCOMPARE(je::upstreamOfCommit(context, repository.head(), &error), repository.head("HEAD~1"));
        QVERIFY(je::upstreamOfCommit(context, QStringLiteral("--exec=x"), &error).isEmpty());
        QVERIFY(!error.isEmpty());

        je::RebaseRange range = je::readRebaseRange(context, {});
        QCOMPARE(range.entries.size(), 2);
        range.entries[0].action = je::RebaseAction::Reword;
        range.entries[0].newMessage = QStringLiteral("root renamed");
        range.entries[1].action = je::RebaseAction::Edit;
        je::RebaseOutcome outcome = je::runInteractiveRebase(context, {}, range.entries, false);
        QVERIFY(outcome.stopped);
        QVERIFY(!outcome.conflicts);
        QVERIFY2(outcome.stoppedAt.startsWith(QStringLiteral("edit")), qPrintable(outcome.stoppedAt));
        const auto next = je::runGitWorker(context, {"rebase", "--continue"});
        outcome = je::readRebaseState(context, next.ok, next.error);
        QVERIFY(!outcome.stopped);
        QCOMPARE(repository.messages(), QStringList({"root renamed", "second"}));
    }

    void rangeReportsPushedDirtyAndMergedCommits() {
        Repository repository;
        initRepository(repository);
        repository.commit("a.txt", "1\n", "c1");
        repository.commit("b.txt", "2\n", "c2");
        repository.commit("c.txt", "3\n", "c3");
        bool ok = false;
        git(repository.root(), {"update-ref", "refs/remotes/origin/main", repository.head("HEAD~1")}, &ok);
        QVERIFY(ok);
        writeFile(QDir(repository.root()).filePath("a.txt"), "changed\n");
        const je::GitContext context = repository.context();
        je::RebaseRange range = je::readRebaseRange(context, repository.head("HEAD~2"));
        QCOMPARE(range.entries.size(), 2);
        auto entries = range.entries;
        QVERIFY(find(entries, "c2")->pushed);
        QVERIFY(!find(entries, "c3")->pushed);
        QVERIFY(range.dirty);
        QVERIFY(!range.hasMerges);
        QVERIFY(!je::readRebaseRange(context, QStringLiteral("no-such-branch")).error.isEmpty());

        git(repository.root(), {"checkout", "-q", "--", "a.txt"}, &ok);
        git(repository.root(), {"checkout", "-q", "-b", "side", "HEAD~1"}, &ok);
        repository.commit("d.txt", "4\n", "side");
        git(repository.root(), {"checkout", "-q", "main"}, &ok);
        git(repository.root(), {"merge", "-q", "--no-ff", "-m", "merge side", "side"}, &ok);
        QVERIFY(ok);
        range = je::readRebaseRange(context, repository.head("HEAD~2"));
        QVERIFY(range.hasMerges);
        QString error;
        QVERIFY(je::upstreamOfCommit(context, repository.head(), &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }
};

QTEST_MAIN(TestGitRebase)
#include "test_git_rebase.moc"
