// 自己改的不必再審查一次：只要別人碰過，就一定還會列出來。
// The user's own changes need no second look, but whatever somebody else touched is always shown.
#include "core/Checkpoints.h"
#include "core/OwnEdits.h"
#include "core/Review.h"
#include "ui/CodeEditor.h"
#include "ui/ReplaceJob.h"
#include "ui/ReviewPanel.h"

#include "core/ReviewComments.h"

#include "GitFixture.h"

#include <QDir>
#include <QLabel>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QToolButton>

namespace {

using je::OwnEdit;

constexpr int kRounds = 400;
constexpr int kTimeoutMs = 30000;

QString numbered(int count) {
    QString text;
    for (int i = 0; i < count; ++i) {
        text += QStringLiteral("line %1\n").arg(i);
    }
    return text;
}

QString with(QString text, const QString& from, const QString& to) {
    Q_ASSERT(text.contains(from));
    return text.replace(from, to);
}

int ownCount(const QString& before, const QString& after, const QList<OwnEdit>& edits) {
    QList<je::DiffHunk> changes;
    for (const je::ReviewHunk& hunk : je::reviewHunks("f", before, after)) {
        changes.append(hunk.range);
    }
    return static_cast<int>(je::ownChanges(before, after, changes, edits).size());
}

/// 每一行記得是誰寫的 / Every line remembers who wrote it.
struct Line {
    QString text;
    bool agent = false;
};

QString joined(const QList<Line>& lines) {
    QStringList texts;
    for (const Line& line : lines) {
        texts.append(line.text);
    }
    return texts.join(u'\n');
}

}  // namespace

class TestOwnEdits : public QObject {
    Q_OBJECT

    QTemporaryDir store_;

    je::CheckpointStore open(const TestRepo& repo) { return je::openCheckpointStore(repo.context(), store_.path(), nullptr); }

    static int unseen(const je::Review& review, bool countOwn = true) {
        int count = 0;
        for (const je::ReviewFile& file : review.files) {
            count += static_cast<int>(std::count_if(file.hunks.cbegin(), file.hunks.cend(), [&](const je::ReviewHunk& hunk) { return !review.isSeen(hunk.id, {countOwn, false}); }));
        }
        return count;
    }

private slots:
    void savesInARowAreOneEdit() {
        QList<OwnEdit> edits;
        je::appendOwnEdit(edits, {"a", "b"});
        je::appendOwnEdit(edits, {"b", "c"});
        je::appendOwnEdit(edits, {"c", "c"});
        QCOMPARE(edits, (QList<OwnEdit>{{"a", "c"}}));
        // 中間有別人改過 / Somebody else changed it in between.
        je::appendOwnEdit(edits, {"x", "y"});
        QCOMPARE(edits.size(), 2);
        // 改回原樣等於沒改 / Going back is no change at all.
        je::appendOwnEdit(edits, {"y", "x"});
        QCOMPARE(edits.size(), 1);
        // 同一份內容又多看了一處，後面的取代前面的 / One more change seen in the same content replaces the earlier record.
        je::appendOwnEdit(edits, {"1", "3", OwnEdit::Kind::Seen});
        je::appendOwnEdit(edits, {"2", "3", OwnEdit::Kind::Seen});
        QCOMPARE(edits.size(), 2);
        QCOMPARE(edits.last().before, QString("2"));
        for (int i = 0; i < 100; ++i) {
            je::appendOwnEdit(edits, {QString::number(2 * i), QString::number(2 * i + 1)});
        }
        QCOMPARE(edits.size(), 32);
        QCOMPARE(edits.last().after, QString("199"));
    }

    void onlyWhatOthersDidIsLeft() {
        const QString base = numbered(40);
        const QString mine = with(base, "line 5\n", "mine\n");
        QCOMPARE(ownCount(base, mine, {{base, mine}}), 1);
        QCOMPARE(ownCount(base, mine, {}), 0);
        // 代理改了別的地方 / An agent changed another place, before or after me.
        const QString both = with(mine, "line 30\n", "agent\n");
        QCOMPARE(ownCount(base, both, {{base, mine}}), 1);
        const QString agent = with(base, "line 30\n", "agent\n");
        QCOMPARE(ownCount(base, both, {{agent, both}}), 1);
        // 代理改了我寫的那一行，或緊鄰的行 / The agent changed my line, or the one next to it.
        QCOMPARE(ownCount(base, with(mine, "mine\n", "agent\n"), {{base, mine}}), 0);
        QCOMPARE(ownCount(base, with(mine, "line 6\n", "agent\n"), {{base, mine}}), 0);
        // 我改了代理寫、還沒看過的那一行 / I changed a line that the agent wrote and I had not reviewed.
        const QString fixedByMe = with(agent, "agent\n", "agent, fixed\n");
        QCOMPARE(ownCount(base, fixedByMe, {{agent, fixedByMe}}), 0);
        // 看過之後再改就不用再看 / Once it was seen, my own fix needs no second look.
        QCOMPARE(ownCount(base, fixedByMe, {{base, agent, OwnEdit::Kind::Seen}, {agent, fixedByMe}}), 1);
        // 代理又改了一次 / Then the agent changed it once more.
        QCOMPARE(ownCount(base, with(fixedByMe, "fixed", "again"), {{base, agent, OwnEdit::Kind::Seen}, {agent, fixedByMe}}), 0);
    }

    void aNewFileCountsWhenIWroteAllOfIt() {
        QCOMPARE(ownCount("", "mine\n", {{"", "mine\n"}}), 1);
        QCOMPARE(ownCount("", "agent\nmine\n", {{"agent\n", "agent\nmine\n"}}), 0);
        QCOMPARE(ownCount("", "agent\nmine\n", {}), 0);
    }

    // 隨機交錯修改，每一行都知道是誰寫的 / Random edits by both sides, with every line knowing its author.
    void whatAnAgentWroteIsNeverHidden() {
        QRandomGenerator random(20261226);
        int hidden = 0;
        for (int round = 0; round < kRounds; ++round) {
            QList<Line> lines;
            for (int i = 0; i < 30; ++i) {
                // 重複的行最容易對錯位置 / Repeated lines are the easiest to align wrongly.
                lines.append({i % 3 == 0 ? QStringLiteral("}") : QStringLiteral("line %1").arg(i)});
            }
            const QString base = joined(lines);
            QList<OwnEdit> edits;
            for (int step = 0; step < 6; ++step) {
                const bool agent = random.bounded(2) == 0;
                const QString before = joined(lines);
                const int at = random.bounded(static_cast<int>(lines.size()));
                const Line written{QStringLiteral("%1 %2.%3").arg(agent ? "agent" : "user").arg(round).arg(step), agent};
                switch (random.bounded(agent ? 2 : 3)) {
                case 0: lines[at] = written; break;
                case 1: lines.insert(at, written); break;
                default: lines.removeAt(at); break;
                }
                if (!agent) {
                    je::appendOwnEdit(edits, {before, joined(lines)});
                }
            }
            const QString now = joined(lines);
            const QList<je::ReviewHunk> hunks = je::reviewHunks("f", base, now);
            QList<je::DiffHunk> changes;
            for (const je::ReviewHunk& hunk : hunks) {
                changes.append(hunk.range);
            }
            const QSet<int> own = je::ownChanges(base, now, changes, edits);
            hidden += static_cast<int>(own.size());
            for (const int index : own) {
                const je::DiffHunk& change = changes.at(index);
                for (int line = change.currentStart; line < change.currentStart + change.currentCount; ++line) {
                    QVERIFY2(!lines.at(line).agent, qPrintable(QStringLiteral("round %1, line %2").arg(round).arg(line)));
                }
            }
        }
        QVERIFY(hidden > kRounds / 4);
    }

    void theEditorReportsWhatTheUserSaved() {
        QTemporaryDir dir;
        const QString path = dir.filePath("a.py");
        const auto put = [&path](const QByteArray& bytes) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(bytes);
        };
        put("one\r\ntwo\r\nthree\r\n");
        je::CodeEditor editor;
        QList<je::SavedText> saves;
        connect(&editor, &je::CodeEditor::ownChangesSaved, &editor, [&saves](const QString&, const QList<je::SavedText>& more) { saves = more; });
        QString error;
        QVERIFY(editor.loadFile(path, &error));
        editor.insertPlainText("mine\n");
        QVERIFY(editor.save(&error));
        QCOMPARE(saves.size(), 1);
        QCOMPARE(saves[0].before, QByteArray("one\r\ntwo\r\nthree\r\n"));
        QCOMPARE(saves[0].after, QByteArray("mine\r\none\r\ntwo\r\nthree\r\n"));

        // 代理改緩衝區，前後都有我打的字 / An agent edits the buffer between two edits of mine.
        saves.clear();
        editor.insertPlainText("A\n");
        editor.beginOthersChange();
        editor.moveCursor(QTextCursor::End);
        editor.insertPlainText("agent\n");
        editor.endOthersChange();
        editor.insertPlainText("B\n");
        QVERIFY(editor.save(&error));
        QCOMPARE(saves.size(), 2);
        QVERIFY(saves[0].after.contains("A\n") && !saves[0].after.contains("agent"));
        QVERIFY(saves[1].before.contains("agent") && !saves[1].before.contains("B"));
        QVERIFY(saves[1].after.contains("agent\r\nB\r\n"));

        // 別人剛改過磁碟上的檔案，就分不清了 / Somebody else just changed the file, so nothing can be told apart.
        saves.clear();
        put("changed by an agent\n");
        editor.insertPlainText("C\n");
        QVERIFY(editor.save(&error));
        QVERIFY(saves.isEmpty());

        const QString copy = dir.filePath("new.py");
        QVERIFY(editor.saveAs(copy, &error));
        QCOMPARE(saves.size(), 1);
        QVERIFY(saves[0].before.isEmpty() && saves[0].after.contains("C\r\n"));
    }

    void aLargeFileReportsItToo() {
        QTemporaryDir dir;
        const QString path = dir.filePath("big.txt");
        const QByteArray text = numbered(20000).toUtf8();
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(text) == text.size());
        file.close();
        je::CodeEditor editor;
        QList<je::SavedText> saves;
        connect(&editor, &je::CodeEditor::ownChangesSaved, &editor, [&saves](const QString&, const QList<je::SavedText>& more) { saves = more; });
        QString error;
        QVERIFY(editor.loadFile(path, &error));
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading(), kTimeoutMs);
        editor.insertPlainText("mine\n");
        QVERIFY(editor.save(&error));
        QTRY_COMPARE_WITH_TIMEOUT(saves.size(), 1, kTimeoutMs);
        QCOMPARE(saves[0].before, text);
        QCOMPARE(saves[0].after, "mine\n" + text);
    }

    void replacingInAClosedFileIsReported() {
        QTemporaryDir dir;
        const QString path = dir.filePath("a.py");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("old = 1\n") > 0);
        file.close();
        je::ReplaceJob job;
        QList<je::SavedText> saves;
        connect(&job, &je::ReplaceJob::written, &job, [&saves](const QString&, const QList<je::SavedText>& more) { saves += more; });
        QSignalSpy finished(&job, &je::ReplaceJob::finished);
        job.startWorkspace({{path, {{{{0, 0}, {0, 3}}, "new"}}}}, {}, [](const QString&) -> je::CodeEditor* { return nullptr; });
        QVERIFY(finished.wait(kTimeoutMs));
        QCOMPARE(saves.size(), 1);
        QCOMPARE(saves[0].before, QByteArray("old = 1\n"));
        QCOMPARE(saves[0].after, QByteArray("new = 1\n"));
    }

    void theReviewLeavesOutMyOwnChanges() {
        TestRepo repo;
        repo.init();
        repo.git({"checkout", "--", "."});
        const je::CheckpointStore store = open(repo);
        const QByteArray original = "one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\n";
        const QByteArray mine = "one\nMINE\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten\n";
        const QString file = repo.dir.filePath("example.txt");
        repo.write("example.txt", mine);
        je::recordSaves(store, file, {{original, mine}});
        QCOMPARE(unseen(je::readReview(store, {})), 0);
        QCOMPARE(unseen(je::readReview(store, {}), false), 1);

        const QByteArray agent = QByteArray(mine).replace("nine", "AGENT");
        repo.write("example.txt", agent);
        je::Review review = je::readReview(store, {});
        QCOMPARE(review.files.size(), 1);
        QCOMPARE(review.files[0].hunks.size(), 2);
        QCOMPARE(unseen(review), 1);
        const QByteArray agents = review.files[0].hunks[1].id;
        QVERIFY(!review.isSeen(agents, {}));

        // 還原代理的再復原：那一處還是沒看過，我的還是我的 / Revert the agent's change and undo that: it is unseen again, and mine stays mine.
        const je::RevertResult reverted = je::revertReviewed(store, review.files[0], agents);
        QVERIFY2(reverted.error.isEmpty(), qPrintable(reverted.error));
        QCOMPARE(unseen(je::readReview(store, {})), 0);
        QCOMPARE(je::undoRevert(store, reverted.files), QString());
        QCOMPARE(unseen(je::readReview(store, {})), 1);

        // 看過之後自己又改了同一行 / Seen, and then changed by myself.
        je::recordSeenTexts(store, review.files[0].change, {}, {agents});
        const QByteArray fixedByMe = QByteArray(agent).replace("AGENT", "AGENT, FIXED");
        repo.write("example.txt", fixedByMe);
        je::recordSaves(store, file, {{agent, fixedByMe}});
        QCOMPARE(unseen(je::readReview(store, {})), 0);
        // 提交不影響 / A commit makes no difference.
        repo.git({"commit", "-am", "both"});
        repo.write("example.txt", QByteArray(fixedByMe).replace("five", "AGENT 2"));
        QCOMPARE(unseen(je::readReview(store, {})), 1);

        review = je::readReview(store, {});
        QVERIFY(je::finishReview(store, review.to));
        QVERIFY(je::readOwnEdits(store, "example.txt").isEmpty());
        QCOMPARE(je::readReview(store, {}).files.size(), 0);
    }

    void filesOutsideAreLeftAlone() {
        TestRepo repo;
        repo.init();
        const je::CheckpointStore store = open(repo);
        QCOMPARE(je::pathInStore(store, repo.dir.filePath("sub/a.py")), QString("sub/a.py"));
        QCOMPARE(je::pathInStore(store, QDir(repo.dir.path()).filePath("../else.py")), QString());
        je::recordSaves(store, repo.dir.filePath("image.bin"), {{QByteArray("a\0b", 3), QByteArray("a\0c", 3)}});
        QVERIFY(je::readOwnEdits(store, "image.bin").isEmpty());
        QVERIFY(QFile(store.folder + "/own").exists() == false);
    }

    void aSaveIsRecordedEvenWhenTheWindowCloses() {
        TestRepo repo;
        repo.init();
        const QString file = repo.dir.filePath("example.txt");
        {
            je::CheckpointQueue queue(store_.path());
            queue.setProject(repo.dir.path());
            bool opened = false;
            queue.run(nullptr, [](const je::CheckpointStore&, const QString&) {}, [&opened] { opened = true; });
            QTRY_VERIFY_WITH_TIMEOUT(opened, kTimeoutMs);
            queue.keep([file](const je::CheckpointStore& store, const QString&) { je::recordSaves(store, file, {{"a\n", "b\n"}}); });
        }
        const je::CheckpointStore store = open(repo);
        QTRY_COMPARE_WITH_TIMEOUT(je::readOwnEdits(store, "example.txt").size(), 1, kTimeoutMs);
    }

    void theSwitchShowsThemAgain() {
        TestRepo repo;
        repo.init();
        repo.git({"checkout", "--", "."});
        const je::CheckpointStore store = open(repo);
        repo.write("other.txt", "mine\n");
        repo.write("example.txt", "agent\n");
        je::recordSaves(store, repo.dir.filePath("other.txt"), {{"other\n", "mine\n"}});
        je::CheckpointQueue queue(store_.path());
        je::ReviewCommentStore comments(&queue);
        je::ReviewPanel panel(&queue, &comments, {{}, [](const QString&) { return false; }, {}, {}, {}}, nullptr);
        queue.setProject(repo.dir.path());
        panel.resize(1200, 700);
        panel.show();
        QTRY_VERIFY_WITH_TIMEOUT(panel.hasShownDifference(), kTimeoutMs);
        QCOMPARE(panel.unseenCount(), 1);
        // 先開還沒看過的那個檔案 / It opens at the file that still needs a look.
        QCOMPARE(panel.review().files.at(panel.currentFile()).change.path, QString("example.txt"));
        auto* button = panel.findChild<QToolButton*>("countOwn");
        const auto mentionsOwn = [&panel] {
            const auto labels = panel.findChildren<QLabel*>();
            return std::any_of(labels.cbegin(), labels.cend(), [](const QLabel* label) { return label->text().contains("Your own, counted as seen: 1"); });
        };
        QVERIFY(button->isChecked() && mentionsOwn());
        button->click();
        QCOMPARE(panel.unseenCount(), 2);
        QVERIFY(!mentionsOwn());
        button->click();
        QCOMPARE(panel.unseenCount(), 1);
        panel.hide();
        bool idle = false;
        queue.run(nullptr, [](const je::CheckpointStore&, const QString&) {}, [&idle] { idle = true; });
        QTRY_VERIFY_WITH_TIMEOUT(idle, kTimeoutMs);
    }
};

QTEST_MAIN(TestOwnEdits)
#include "test_own_edits.moc"
