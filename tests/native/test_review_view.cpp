// 審查畫面：只差空白的修改、寫在好幾行上的意見、圖片的前後。
// The review window: whitespace-only changes, comments over several lines, and images before and after.
#include "core/Checkpoints.h"
#include "core/Review.h"
#include "core/ReviewCommentFile.h"
#include "core/ReviewComments.h"
#include "core/SpaceChanges.h"
#include "ui/DiffView.h"
#include "ui/ImageComparison.h"
#include "ui/ImageViewer.h"
#include "ui/ReviewPanel.h"

#include "GitFixture.h"

#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTextBlock>
#include <QToolButton>

#include <algorithm>

namespace {

constexpr int kTimeoutMs = 20000;

struct Fixture {
    je::CheckpointQueue queue;
    je::ReviewCommentStore comments;
    QStringList sent;
    je::ReviewPanel panel;

    Fixture(const QString& store, const QString& project)
        : queue(store), comments(&queue), panel(&queue, &comments, {{}, [](const QString&) { return false; }, [this](const QString& text) { sent.append(text); }, {}, {}}, nullptr) {
        queue.setProject(project);
        panel.resize(1200, 700);
        panel.show();
        panel.setFocus();
    }

    ~Fixture() {
        panel.hide();
        queue.run(nullptr, [](const je::CheckpointStore&, const QString&) {});
        if (!QTest::qWaitFor([this] { return !queue.findChild<QFutureWatcherBase*>(); }, kTimeoutMs)) {
            QTest::qFail("Review jobs did not finish before teardown", __FILE__, __LINE__);
        }
    }

    void press(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QTest::keyClick(panel.focusWidget() != nullptr ? panel.focusWidget() : &panel, key, modifiers);
    }

    /// 換檔案時，舊的檢視要等事件迴圈才刪掉 / After changing files, the old view is only deleted by the event loop.
    je::DiffView* diff() const {
        const auto views = panel.findChildren<QWidget*>("reviewDiff");
        const auto shown = std::find_if(views.cbegin(), views.cend(), [](const QWidget* view) { return view->isVisible(); });
        return shown == views.cend() ? nullptr : static_cast<je::DiffView*>(*shown);
    }

    bool shows(const QString& text) const {
        const auto labels = panel.findChildren<QLabel*>();
        return std::any_of(labels.cbegin(), labels.cend(), [&text](const QLabel* label) { return label->isVisible() && label->text().contains(text); });
    }
};

QByteArray picture(const QSize& size, Qt::GlobalColor color) {
    QImage image(size, QImage::Format_RGB32);
    image.fill(color);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

QList<je::SideBySideRow::Kind> kindsOf(const QString& before, const QString& after, je::SpaceMeaning meaning) {
    QList<je::SideBySideRow::Kind> kinds;
    const auto rows = je::alignTexts(je::compareText(before, after), meaning).rows;
    for (const je::SideBySideRow& row : rows) {
        kinds.append(row.kind);
    }
    return kinds;
}

}  // namespace

class TestReviewView : public QObject {
    Q_OBJECT

    QTemporaryDir store_;

    static bool writeComments(const QString& path, const QByteArray& bytes) {
        QSaveFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
    }

    static QByteArray readComments(const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    void waitForWrites(je::CheckpointQueue& queue) {
        auto idle = std::make_shared<bool>(false);
        queue.run(this, [](const je::CheckpointStore&, const QString&) {}, [idle] { *idle = true; });
        QTRY_VERIFY_WITH_TIMEOUT(*idle, kTimeoutMs);
    }

private slots:
    void rememberOnlyDisplayedVersionAndRecheckComments() {
        TestRepo repo;
        repo.init();
        Fixture fixture(store_.path(), repo.dir.path());
        auto& panel = fixture.panel;
        QTRY_VERIFY_WITH_TIMEOUT(panel.hasShownDifference(), kTimeoutMs);
        std::optional<je::Checkpoint> point;
        fixture.queue.takeHandoff(&panel, [&point](const auto& saved, const QString&) { point = saved; });
        QTRY_VERIFY_WITH_TIMEOUT(point.has_value(), kTimeoutMs);
        fixture.comments.add({.path = "example.txt", .line = 1, .code = "anchor", .text = "question"});
        fixture.comments.setHandled(1, true, "answered");
        repo.write("example.txt", "anchor\nfirst\n");
        panel.reviewHandoff(2, *point, {1});
        QTRY_COMPARE_WITH_TIMEOUT(panel.review().from, point->tree, kTimeoutMs);
        auto* remember = panel.findChild<QPushButton*>("rememberHandoff");
        auto* toggle = panel.findChild<QPushButton*>("toggleHandoff");
        auto* filter = panel.findChild<QCheckBox*>("handoffCommentsOnly");
        auto* list = panel.findChild<QListWidget*>("reviewComments");
        QVERIFY(remember && toggle && filter && list);
        QVERIFY(list->item(0)->text().contains("Recheck"));
        filter->click();
        QSignalSpy confirmed(&panel, &je::ReviewPanel::handoffConfirmed);
        QSignalSpy inspected(&panel, &je::ReviewPanel::handoffInspected);
        const QString seen = panel.review().to;
        repo.write("example.txt", "anchor\nsecond\nanchor\n");
        remember->click();
        QCOMPARE(confirmed.count(), 1);
        QCOMPARE(confirmed.first().at(1).toString(), seen);
        toggle->click();
        QTRY_COMPARE_WITH_TIMEOUT(panel.review().from, seen, kTimeoutMs);
        QVERIFY(panel.review().to != seen);
        QVERIFY(!inspected.isEmpty());
        QCOMPARE(inspected.last().at(2).toInt(), -1);
        QVERIFY(!filter->isChecked());
        QVERIFY(list->item(0)->text().contains("Locate manually"));
        QVERIFY(fixture.comments.find(1)->handled);
        toggle->click();
        QTRY_COMPARE_WITH_TIMEOUT(panel.review().from, point->tree, kTimeoutMs);
        QVERIFY(!filter->isChecked());
        QVERIFY(inspected.last().at(2).toInt() >= 0);
        panel.reviewHandoff(3, *point, {1}, QString(40, u'a'), point->time);
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isLoading(), kTimeoutMs);
        const auto previous = panel.review().to;
        toggle->click();
        QTRY_VERIFY_WITH_TIMEOUT(!panel.isLoading(), kTimeoutMs);
        QCOMPARE(panel.review().to, previous);
        QCOMPARE(panel.review().from, point->tree);
        QVERIFY(filter->text().contains("#3"));
        QVERIFY(fixture.shows("no longer available"));
    }

    void onlyMeaninglessSpaceIsIgnored_data() {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QString>("before");
        QTest::addColumn<QString>("after");
        QTest::addColumn<bool>("same");
        QTest::newRow("end of line") << "a.py" << "x = 1" << "x = 1  " << true;
        QTest::newRow("python indentation") << "a.py" << "    return x" << "return x" << false;
        QTest::newRow("python tab") << "a.py" << "    return x" << "\treturn x" << false;
        QTest::newRow("brace indentation") << "a.ts" << "    return x;" << "return x;" << true;
        QTest::newRow("wider gap") << "a.py" << "x   = 1" << "x = 1" << true;
        QTest::newRow("gap in a string") << "a.py" << "x = 'a  b'" << "x = 'a b'" << false;
        QTest::newRow("end of line after a string") << "a.py" << "x = 'a  b'" << "x = 'a  b' " << true;
        // Shell 的 x=1 與 x = 1 完全不同，所以多出或少掉的空白不算 / In a shell x=1 and x = 1 differ, so a space that comes or goes is a change.
        QTest::newRow("new gap") << "a.sh" << "x=1" << "x = 1" << false;
        QTest::newRow("words joined") << "a.cpp" << "int x;" << "intx;" << false;
        QTest::newRow("unknown file") << "Makefile" << "\trun" << "    run" << false;
        // 行尾兩個空白在 Markdown 是換行 / Two spaces at the end are a line break in Markdown.
        QTest::newRow("markdown") << "a.md" << "text" << "text  " << false;
        QTest::newRow("yaml") << "a.yml" << "a: b" << "  a: b" << false;
        QTest::newRow("text") << "a.cpp" << "x = 1;" << "x = 2;" << false;
    }

    void onlyMeaninglessSpaceIsIgnored() {
        QFETCH(QString, path);
        QFETCH(QString, before);
        QFETCH(QString, after);
        QTEST(je::sameButSpace(before, after, je::spaceMeaning(path)), "same");
    }

    void blankLinesCountAsSpaceButNewCodeDoesNot() {
        const auto only = [](const QString& before, const QString& after, const QString& path) {
            const je::TextComparison texts = je::compareText(before, after);
            return std::all_of(texts.hunks.cbegin(), texts.hunks.cend(), [&](const je::DiffHunk& hunk) { return je::isSpaceOnly(texts.left, texts.right, hunk, je::spaceMeaning(path)); });
        };
        QVERIFY(only("a\nb\n", "a\n\n\nb\n", "a.py"));
        QVERIFY(only("a\n\nb\n", "a\nb", "a.cpp"));
        QVERIFY(!only("a\n\nb\n", "a\nb\n", "a.md"));
        QVERIFY(!only("a\nb\n", "a\nnew\nb\n", "a.py"));
        QVERIFY(!only("a\nb\n", "a\n", "a.cpp"));
        QVERIFY(!only("a\nb\nc\n", "a\nc\nb\n", "a.cpp"));
    }

    void linesMovedIntoABlockFaceEachOther() {
        using Kind = je::SideBySideRow::Kind;
        const QString before = "start\n  one();\n  two();\nend\n";
        const QString after = "start\n  if (ready) {\n    one();\n    two();\n  }\nend\n";
        QCOMPARE(kindsOf(before, after, je::SpaceMeaning::None), (QList<Kind>{Kind::Same, Kind::Added, Kind::Space, Kind::Space, Kind::Added, Kind::Same, Kind::Same}));
        // 縮排有意義時仍然對在一起，但算修改 / Where indentation matters they still face each other, but count as changed.
        QCOMPARE(kindsOf(before, after, je::SpaceMeaning::Indentation), (QList<Kind>{Kind::Same, Kind::Added, Kind::Changed, Kind::Changed, Kind::Added, Kind::Same, Kind::Same}));
        const je::TextComparison texts = je::compareText(before, after);
        const je::AlignedText aligned = je::alignTexts(texts, je::SpaceMeaning::None);
        QCOMPARE(aligned.hunks, (QList<je::DiffHunk>{{1, 4, 1, 4}}));
        QCOMPARE(aligned.rows.at(2).leftLine, 1);
        QCOMPARE(aligned.rows.at(2).rightLine, 2);
        // 每一行都要出現一次，順序不變 / Every line appears once, in its order.
        for (const auto meaning : {std::optional<je::SpaceMeaning>(), std::optional(je::SpaceMeaning::None), std::optional(je::SpaceMeaning::Indentation)}) {
            QStringList left;
            QStringList right;
            for (const je::SideBySideRow& row : je::alignTexts(texts, meaning).rows) {
                left += row.leftLine >= 0 ? QStringList{row.left} : QStringList();
                right += row.rightLine >= 0 ? QStringList{row.right} : QStringList();
            }
            QCOMPARE(left, texts.left);
            QCOMPARE(right, texts.right);
        }
    }

    void whitespaceChangesCanCountAsSeen() {
        TestRepo repo;
        repo.init();
        repo.write("layout.ts", "function a() {\nreturn 1;\n}\n");
        repo.write("logic.py", "def a():\n    for x in y:\n        pass\n        return x\n");
        repo.git({"add", "."});
        repo.git({"commit", "-qm", "more"});
        repo.write("layout.ts", "function a() {\n    return 1;\n}\n");
        repo.write("logic.py", "def a():\n    for x in y:\n        pass\n    return x\n");
        {
            Fixture fixture(store_.path(), repo.dir.path());
            QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), kTimeoutMs);
            // 預設什麼都不略過 / Nothing is passed over unless asked for.
            QCOMPARE(fixture.panel.unseenCount(), 2);
            QCOMPARE(fixture.panel.review().files.at(fixture.panel.currentFile()).change.path, QString("layout.ts"));
            fixture.press(Qt::Key_W);
            QVERIFY(fixture.panel.findChild<QToolButton*>("ignoreSpace")->isChecked());
            // Python 的縮排決定程式怎麼跑，還是要看 / Indentation decides what Python does, so that one still needs a look.
            QCOMPARE(fixture.panel.unseenCount(), 1);
            QVERIFY(fixture.shows("Whitespace only, counted as seen: 1"));
            QTRY_VERIFY_WITH_TIMEOUT(fixture.diff() != nullptr && fixture.diff()->currentHunk() == 0, kTimeoutMs);
            fixture.press(Qt::Key_J);
            QTRY_COMPARE_WITH_TIMEOUT(fixture.panel.review().files.at(fixture.panel.currentFile()).change.path, QString("logic.py"), kTimeoutMs);
            fixture.press(Qt::Key_M);
            QCOMPARE(fixture.panel.unseenCount(), 0);
        }
        Fixture again(store_.path(), repo.dir.path());
        auto* button = again.panel.findChild<QToolButton*>("ignoreSpace");
        QVERIFY(button->isChecked());
        button->click();
        QVERIFY(!je::savedSeenRule().space);
        QVERIFY(je::savedSeenRule().own);
    }

    void foldSurvivesWhitespaceRealignment() {
        TestRepo repo;
        repo.init();
        const QByteArray context = QByteArray("context\n").repeated(40);
        repo.write("example.txt", context + "old\n" + context);
        repo.git({"add", "."});
        repo.git({"commit", "-qm", "context"});
        repo.write("example.txt", context + "new\n" + context);
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.diff() && fixture.diff()->currentHunk() == 0, kTimeoutMs);
        auto* fold = fixture.panel.findChild<QToolButton*>("foldUnchanged");
        QVERIFY(fold && !fold->isChecked());
        fixture.press(Qt::Key_F);
        QVERIFY(fold->isChecked());
        const auto visible = [&fixture](int n) { return fixture.diff()->rightEditor()->document()->findBlockByNumber(n).isVisible(); };
        QVERIFY(!visible(10));
        QVERIFY(!visible(70));
        fixture.press(Qt::Key_W);
        QTRY_VERIFY_WITH_TIMEOUT(fixture.diff() && fixture.diff()->currentHunk() == 0, kTimeoutMs);
        QVERIFY(!visible(10));
        QVERIFY(!visible(70));
        QCOMPARE(fixture.diff()->rightLineAtCursor(), 40);
        QCOMPARE(fixture.panel.unseenCount(), 1);
        fold->click();
        QVERIFY(visible(10));
        QVERIFY(visible(70));
        QCOMPARE(fixture.diff()->selectedLines()->text, QString("new"));
        fixture.press(Qt::Key_W);
    }

    void draftIncludesOnlyCheckedOpenComments() {
        TestRepo repo;
        repo.init();
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), kTimeoutMs);
        for (int line = 1; line <= 4; ++line) {
            je::ReviewComment comment;
            comment.path = "example.txt";
            comment.line = line;
            comment.text = QStringLiteral("建議 %1").arg(line);
            fixture.comments.add(comment);
        }
        auto* list = fixture.panel.findChild<QListWidget*>("reviewComments");
        auto* add = fixture.panel.findChild<QPushButton*>("draftReviewComments");
        QVERIFY(list && add);
        QTRY_COMPARE_WITH_TIMEOUT(list->count(), 4, kTimeoutMs);
        QSignalSpy drafted(&fixture.panel, &je::ReviewPanel::draftRequested);
        add->click();
        QVERIFY(drafted.isEmpty());
        list->setFocus();
        list->setCurrentRow(0);
        fixture.press(Qt::Key_Space);
        QCOMPARE(list->item(0)->checkState(), Qt::Checked);
        list->item(2)->setCheckState(Qt::Checked);
        list->item(3)->setCheckState(Qt::Checked);
        fixture.comments.setHandled(4, true);
        add->click();
        QCOMPARE(drafted.count(), 1);
        QCOMPARE(drafted.first().first().value<QList<int>>(), (QList<int>{1, 3}));
        QVERIFY(fixture.sent.isEmpty());
        fixture.press(Qt::Key_T);
        QCOMPARE(fixture.sent.size(), 1);
        QVERIFY(fixture.sent.first().contains("建議 2"));
        QVERIFY(!fixture.sent.first().contains("建議 4"));
    }

    void repeatedHandoffsCanBeSelectedSeparately() {
        TestRepo repo;
        repo.init();
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), kTimeoutMs);
        auto* bases = fixture.panel.findChild<QComboBox*>();
        QVERIFY(bases);
        QList<je::Checkpoint> points;
        connect(&fixture.queue, &je::CheckpointQueue::recorded, &fixture.panel, [&points](const je::Checkpoint& point) { points.append(point); });
        fixture.queue.takeHandoff(this, {});
        fixture.queue.takeHandoff(this, {});
        QTRY_COMPARE_WITH_TIMEOUT(points.size(), 2, kTimeoutMs);
        const int first = bases->findText("Before handoff", Qt::MatchStartsWith);
        QVERIFY(first >= 0);
        QVERIFY(bases->itemText(first) != bases->itemText(first + 1));
        QCOMPARE(bases->itemData(first, Qt::ToolTipRole).toString(), repo.dir.path());
        bases->activated(first + 1);
        QTRY_COMPARE_WITH_TIMEOUT(fixture.panel.review().request.handoffTime, points.first().time, kTimeoutMs);
        QCOMPARE(bases->currentIndex(), first + 1);
        QVERIFY(fixture.panel.review().files.isEmpty());
        bases->activated(first);
        QTRY_COMPARE_WITH_TIMEOUT(fixture.panel.review().request.handoffTime, points.last().time, kTimeoutMs);
        QCOMPARE(bases->currentIndex(), first);
    }

    void handoffWaitsForItsSeenFile() {
        TestRepo repo;
        repo.init();
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), kTimeoutMs);
        std::optional<je::Checkpoint> point;
        fixture.queue.takeHandoff(&fixture.panel, [&point](const auto& saved, const QString&) { point = saved; });
        QTRY_VERIFY_WITH_TIMEOUT(point.has_value(), kTimeoutMs);
        repo.write("other.txt", "changed after handoff\n");
        fixture.panel.reviewHandoff(7, *point, {});
        QTRY_COMPARE_WITH_TIMEOUT(fixture.panel.review().request.handoffTime, point->time, kTimeoutMs);
        const auto store = je::openCheckpointStore(repo.context(), store_.path(), nullptr);
        QVERIFY(store.isValid());
        const QString path = store.folder + "/seen";
        QVERIFY(QDir().mkdir(path));
        QSignalSpy messages(&fixture.panel, &je::ReviewPanel::message);
        fixture.panel.finish();
        QVERIFY(messages.isEmpty());
        QTRY_COMPARE(messages.size(), 1);
        QCOMPARE(messages.takeFirst().first().toString(), QString("The review could not be saved."));
        QVERIFY(QDir().rmdir(path));
        fixture.panel.finish();
        QTRY_COMPARE(messages.size(), 1);
        QCOMPARE(messages.takeFirst().first().toString(), QString("Handoff reviewed. The last review is unchanged."));
        QVERIFY(QFileInfo(path).size() > 0);
        QVERIFY(!je::readReview(store, {}).reviewed);
    }

    void directHandoffFiltersOnlyComments() {
        TestRepo repo;
        repo.init();
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), kTimeoutMs);
        std::optional<je::Checkpoint> point;
        fixture.queue.takeHandoff(&fixture.panel, [&point](const auto& saved, const QString&) { point = saved; });
        QTRY_VERIFY_WITH_TIMEOUT(point.has_value(), kTimeoutMs);
        repo.write("example.txt", "after\n");
        repo.write("new.txt", "also changed\n");
        fixture.comments.add({.path = "example.txt", .line = 1, .text = "included"});
        fixture.comments.add({.path = "new.txt", .line = 1, .text = "other task"});
        auto* comments = fixture.panel.findChild<QListWidget*>("reviewComments");
        auto* filter = fixture.panel.findChild<QCheckBox*>("handoffCommentsOnly");
        auto* bases = fixture.panel.findChild<QComboBox*>();
        QVERIFY(comments && filter && bases);
        fixture.panel.reviewHandoff(7, *point, {1});
        QTRY_COMPARE_WITH_TIMEOUT(fixture.panel.review().request.handoffTime, point->time, kTimeoutMs);
        QCOMPARE(fixture.panel.review().files.size(), 2);
        QVERIFY(filter->isVisible() && filter->isChecked() && filter->text().contains("#7"));
        QCOMPARE(comments->count(), 1);
        fixture.press(Qt::Key_T);
        QCOMPARE(fixture.sent.size(), 1);
        QVERIFY(fixture.sent.first().contains("included"));
        QVERIFY(!fixture.sent.first().contains("other task"));
        filter->click();
        QCOMPARE(comments->count(), 2);
        filter->click();
        fixture.comments.remove(1);
        QCOMPARE(comments->count(), 0);
        QVERIFY(filter->isVisible() && filter->text().contains("0 of 1"));
        fixture.press(Qt::Key_T);
        QCOMPARE(fixture.sent.size(), 1);
        fixture.panel.finish();
        bases->activated(0);
        QTRY_COMPARE_WITH_TIMEOUT(fixture.panel.review().request.base, je::ReviewBase::LastReviewed, kTimeoutMs);
        QVERIFY(!fixture.panel.review().reviewed);
        QVERIFY(!filter->isVisible());
        QCOMPARE(comments->count(), 1);
    }

    void expiredAndSupersededHandoffsKeepTheSelectedReview() {
        TestRepo repo;
        repo.init();
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), kTimeoutMs);
        std::optional<je::Checkpoint> point;
        fixture.queue.takeHandoff(&fixture.panel, [&point](const auto& saved, const QString&) { point = saved; });
        QTRY_VERIFY_WITH_TIMEOUT(point.has_value(), kTimeoutMs);
        repo.write("after.txt", "after\n");
        auto expired = *point;
        expired.time = expired.time.addDays(-1);
        fixture.panel.reviewHandoff(1, expired, {});
        fixture.panel.reviewHandoff(2, *point, {});
        QTRY_COMPARE_WITH_TIMEOUT(fixture.panel.review().request.handoffTime, point->time, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(fixture.diff(), kTimeoutMs);
        auto* filter = fixture.panel.findChild<QCheckBox*>("handoffCommentsOnly");
        auto* bases = fixture.panel.findChild<QComboBox*>();
        QVERIFY(filter && bases);
        const int selected = bases->currentIndex();
        const auto* view = fixture.diff();
        fixture.panel.reviewHandoff(3, expired, {});
        QTRY_VERIFY_WITH_TIMEOUT(fixture.shows("no longer available"), kTimeoutMs);
        QCOMPARE(fixture.panel.review().request.handoffTime, point->time);
        QCOMPARE(bases->currentIndex(), selected);
        QCOMPARE(fixture.diff(), view);
        QVERIFY(filter->text().contains("#2"));
        fixture.panel.reviewHandoff(4, *point, {});
        fixture.panel.reset();
        QTRY_VERIFY_WITH_TIMEOUT(!fixture.panel.isLoading(), kTimeoutMs);
        QVERIFY(!filter->isVisible());
        QCOMPARE(fixture.panel.review().request.base, je::ReviewBase::LastReviewed);
    }

    void severalLinesAreChosenWithTheKeyboard() {
        TestRepo repo;
        repo.init();
        repo.write("example.txt", "one\nnew 1\nnew 2\nnew 3\nlast\n");
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), kTimeoutMs);
        while (fixture.panel.review().files.at(fixture.panel.currentFile()).change.path != "example.txt") {
            const int file = fixture.panel.currentFile();
            fixture.press(Qt::Key_J);
            QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.currentFile() != file, kTimeoutMs);
        }
        QTRY_VERIFY_WITH_TIMEOUT(fixture.diff() != nullptr && fixture.diff()->currentHunk() >= 0, kTimeoutMs);
        QPlainTextEdit* right = fixture.diff()->rightEditor();
        right->setFocus();
        const auto line = [&right](const QString& text) {
            QTextCursor cursor = right->document()->find(text);
            cursor.movePosition(QTextCursor::StartOfBlock);
            return cursor;
        };
        right->setTextCursor(line("new 1"));
        fixture.press(Qt::Key_Down, Qt::ShiftModifier);
        fixture.press(Qt::Key_Down, Qt::ShiftModifier);
        fixture.press(Qt::Key_End, Qt::ShiftModifier);
        // 有選取時，單鍵操作仍然有效 / The single keys keep working while lines are selected.
        fixture.press(Qt::Key_C);
        auto* edit = fixture.panel.findChild<QPlainTextEdit*>("reviewCommentEdit");
        QVERIFY(edit->hasFocus());
        QVERIFY(fixture.shows("Comment on example.txt:2-4"));
        QTest::keyClicks(edit, "Merge these");
        QTest::keyClick(edit, Qt::Key_Return, Qt::ControlModifier);
        QTRY_COMPARE_WITH_TIMEOUT(fixture.comments.openCount(), 1, kTimeoutMs);
        const je::ReviewComment written = fixture.comments.comments().first();
        QCOMPARE(written.lines, 3);
        QCOMPARE(written.code, QString("new 1\nnew 2\nnew 3"));
        fixture.press(Qt::Key_T);
        QVERIFY(fixture.sent.value(0).contains("#1 example.txt:2-4\n> new 1\n> new 2\n> new 3\nMerge these\n"));
        // 選到下一行的開頭，那一行不算 / The line at whose start a selection ends does not count.
        QTextCursor cursor = line("new 1");
        cursor.movePosition(QTextCursor::Down, QTextCursor::KeepAnchor);
        right->setTextCursor(cursor);
        QCOMPARE(fixture.diff()->selectedLines()->count, 1);
        QCOMPARE(fixture.diff()->selectedLines()->text, QString("new 1"));
    }

    void aBlockIsFoundAgainAfterChanges() {
        je::ReviewComment comment;
        comment.id = 1;
        comment.path = "a.py";
        comment.line = 2;
        comment.lines = 3;
        comment.code = "}\nb\nc";
        QCOMPARE(je::commentPlace(comment), QString("a.py:2-4"));
        // 只有整段都對得上的地方才算，第一行到處都有 / Only where the whole block stands, since its first line is everywhere.
        QCOMPARE(je::locateComment(comment, {"}", "}", "x", "x", "x", "}", "b", "c"}), std::optional(6));
        QCOMPARE(je::locateComment(comment, {"}", "new", "new", "changed", "b", "c"}), std::optional(1));
        QCOMPARE(je::locateComment(comment, {"x", "y", "b", "c"}), std::optional(2));
        QVERIFY(!je::locateComment(comment, {"x", "y"}).has_value());
        QCOMPARE(je::readReviewComments(je::serializeReviewComments({comment})), QList{comment});
        comment.lines = 40;
        QVERIFY(je::reviewCommentsText({comment}).contains("a.py:2-41\n> }\n> b\n> c\n> …\n"));
        // 以前存的意見沒有行數 / Comments stored earlier have no number of lines.
        QCOMPARE(je::readReviewComments("[{\"id\":1,\"path\":\"a\",\"line\":3}]").first().lines, 1);
    }

    void spaceActivatesTheFocusedButton() {
        TestRepo repo;
        repo.init();
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), kTimeoutMs);
        const int unseen = fixture.panel.unseenCount();
        auto* fold = fixture.panel.findChild<QToolButton*>("foldUnchanged");
        QVERIFY(fold);
        const bool before = fold->isChecked();
        fold->setFocus();
        QTest::keyClick(fold, Qt::Key_Space);
        QCOMPARE(fixture.panel.unseenCount(), unseen);
        QCOMPARE(fold->isChecked(), !before);
        fixture.panel.setFocus();
        fixture.press(Qt::Key_Space);
        QCOMPARE(fixture.panel.unseenCount(), unseen - 1);
    }

    void narrowReviewKeepsEveryToolVisible() {
        TestRepo repo;
        repo.init();
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), kTimeoutMs);
        auto* fold = fixture.panel.findChild<QToolButton*>("foldUnchanged");
        auto* bases = fixture.panel.findChild<QComboBox*>();
        QVERIFY(fold && bases);
        for (int width : {650, 1250, 650}) {
            fixture.panel.resize(width, 580);
            QCoreApplication::processEvents();
            QCOMPARE(fixture.panel.width(), width);
            auto* list = qobject_cast<QListView*>(fixture.panel.focusProxy());
            QVERIFY(list && list->width() <= width / 3);
            const QPoint p = bases->mapTo(&fixture.panel, QPoint());
            const QPoint q = fold->mapTo(&fixture.panel, QPoint());
            QVERIFY(fold->isVisible() && bases->isVisible());
            QCOMPARE(q.y() > p.y() + bases->height(), width == 650);
            for (auto* button : fixture.panel.findChildren<QToolButton*>()) {
                if (button->isVisible() && button->focusPolicy() == Qt::TabFocus) {
                    const QRect area(button->mapTo(&fixture.panel, QPoint()), button->size());
                    QVERIFY2(fixture.panel.rect().contains(area), qPrintable(button->text()));
                    QVERIFY2(button->width() >= button->sizeHint().width(), qPrintable(button->text()));
                }
            }
        }
    }

    void protectsUnreadableComments_data() {
        QTest::addColumn<QByteArray>("original");
        QTest::newRow("invalid JSON") << QByteArray("[{broken");
        QTest::newRow("empty file") << QByteArray();
        QTest::newRow("invalid text") << QByteArray(R"([{"id":7,"path":"a","text":23}])");
        QTest::newRow("duplicate id") << QByteArray(R"([{"id":1,"path":"a"},{"id":1,"path":"b"}])");
        QTest::newRow("invalid reply revision") << QByteArray(R"([{"id":3,"path":"a","replyRevision":"truncated"}])");
        QTest::newRow("bad counter") << QByteArray(R"([{"lastIssuedId":-5}])");
        QTest::newRow("partial row") << QByteArray(R"([{"id":8,"path":"a"},{"id":7}])");
        QTest::newRow("oversize") << (QByteArray("[]") + QByteArray(8 * 1024 * 1024, ' '));
    }

    void protectsUnreadableComments() {
        QFETCH(QByteArray, original);
        TestRepo repo;
        repo.init();
        const auto store = je::openCheckpointStore(repo.context(), store_.path(), nullptr);
        QVERIFY(store.isValid());
        const QString file = store.folder + "/comments.json";
        QVERIFY(writeComments(file, original));
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), kTimeoutMs);
        fixture.press(Qt::Key_C);
        auto* edit = fixture.panel.findChild<QPlainTextEdit*>("reviewCommentEdit");
        QVERIFY(edit && edit->isVisible());
        edit->setPlainText("Keep my draft");
        QTest::keyClick(edit, Qt::Key_Return, Qt::ControlModifier);
        waitForWrites(fixture.queue);
        QVERIFY(readComments(file) == original);
        QVERIFY(edit->isVisible());
        QCOMPARE(edit->toPlainText(), QString("Keep my draft"));
        auto* retry = fixture.panel.findChild<QPushButton*>("reviewCommentsRetry");
        QVERIFY(retry && retry->isVisible());
        auto* copyPath = fixture.panel.findChild<QPushButton*>("reviewCommentsCopyPath");
        QVERIFY(copyPath && copyPath->isVisible());
        if (QGuiApplication::platformName() == "offscreen") {
            copyPath->click();
            QCOMPARE(QDir::fromNativeSeparators(QGuiApplication::clipboard()->text()), file);
        }
        QVERIFY(writeComments(file, R"([{"id":17,"path":"example.txt","text":"Restored"}])"));
        const int unseen = fixture.panel.unseenCount();
        retry->setFocus();
        QTest::keyClick(retry, Qt::Key_Space);
        QCOMPARE(fixture.panel.unseenCount(), unseen);
        QTRY_COMPARE(fixture.comments.openCount(), 1);
        QVERIFY(!retry->isVisible());
        QTest::keyClick(edit, Qt::Key_Return, Qt::ControlModifier);
        QTRY_COMPARE(fixture.comments.openCount(), 2);
        waitForWrites(fixture.queue);
        const auto saved = je::readReviewComments(readComments(file));
        QCOMPARE(saved.size(), 2);
        QCOMPARE(saved.first().text, QString("Restored"));
        QCOMPARE(saved.last().id, 18);
        QCOMPARE(saved.last().text, QString("Keep my draft"));
    }

    void externalCommentEditOffersCopyAndRetry() {
        TestRepo repo;
        repo.init();
        const auto store = je::openCheckpointStore(repo.context(), store_.path(), nullptr);
        QVERIFY(store.isValid());
        const QString file = store.folder + "/comments.json";
        const QByteArray before = R"([{"id":5,"path":"example.txt","text":"Original"}])";
        const QByteArray after = R"([{"id":5,"path":"example.txt","text":"External"}])";
        QVERIFY(writeComments(file, before));
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_COMPARE_WITH_TIMEOUT(fixture.comments.openCount(), 1, kTimeoutMs);
        QVERIFY(writeComments(file, after));
        fixture.comments.setHandled(5, true, "Local reply");
        waitForWrites(fixture.queue);
        QCOMPARE(readComments(file), after);
        auto* retry = fixture.panel.findChild<QPushButton*>("reviewCommentsRetry");
        auto* copy = fixture.panel.findChild<QPushButton*>("reviewCommentsCopyLocal");
        QVERIFY(retry && copy && retry->isVisible() && copy->isVisible());
        const auto shown = fixture.comments.comments();
        fixture.comments.removeHandled(shown);
        waitForWrites(fixture.queue);
        QCOMPARE(fixture.comments.comments(), shown);
        QCOMPARE(je::readReviewComments(fixture.comments.localCopy()), shown);
        retry->click();
        waitForWrites(fixture.queue);
        QCOMPARE(readComments(file), after);
        if (QGuiApplication::platformName() == "offscreen") {
            copy->click();
            const auto backup = je::readReviewComments(QGuiApplication::clipboard()->text().toUtf8());
            QCOMPARE(backup.size(), 1);
            QCOMPARE(backup.first().note, QString("Local reply"));
            QCOMPARE(backup.first().text, QString("Original"));
        }
        QVERIFY(writeComments(file, before));
        retry->click();
        QTRY_VERIFY(!retry->isVisible());
        const auto saved = je::readReviewComments(readComments(file));
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().note, QString("Local reply"));
    }

    void oversizedCommentWriteLeavesTheReadableCopyAlone() {
        TestRepo repo;
        repo.init();
        const auto store = je::openCheckpointStore(repo.context(), store_.path(), nullptr);
        QVERIFY(store.isValid());
        je::ReviewCommentFile file;
        const auto loaded = file.load(store);
        QCOMPARE(loaded.error, je::ReviewCommentFile::Error::None);
        je::ReviewComment comment{.id = 1, .path = "a.txt", .line = 1, .text = "before"};
        QCOMPARE(file.save(store, {comment}, 1).error, je::ReviewCommentFile::Error::None);
        const auto before = readComments(loaded.path);
        comment.text = QString(8 * 1024 * 1024, u'x');
        const auto result = file.save(store, {comment}, 1);
        QCOMPARE(result.error, je::ReviewCommentFile::Error::TooLarge);
        QVERIFY(result.localCopy.size() > 8 * 1024 * 1024);
        QCOMPARE(readComments(loaded.path), before);
        comment.text = "after";
        QCOMPARE(file.save(store, {comment}, 1).error, je::ReviewCommentFile::Error::None);
        QCOMPARE(je::readReviewComments(readComments(loaded.path)), QList{comment});
    }

    void legacyCommentNumbersAndRetiredNumbers() {
        int last = 0;
        const auto orig = je::readReviewComments(R"([{"id":42,"path":"a"},{"id":1,"path":"b"}])", &last);
        QCOMPARE(last, 42);
        QCOMPARE(orig.size(), 2);
        QCOMPARE(je::readReviewComments(je::serializeReviewComments(orig, 7), &last), orig);
        QCOMPARE(last, 42);
        const auto remaining = orig.mid(1);
        const auto bytes = je::serializeReviewComments(remaining, last);
        QCOMPARE(je::readReviewComments(bytes), remaining);
        QCOMPARE(je::readReviewComments(bytes, &last), remaining);
        QCOMPARE(last, 42);
        QVERIFY(je::readReviewComments(je::serializeReviewComments({}, 45), &last).isEmpty());
        QCOMPARE(last, 45);
    }

    void exhaustedNumbersKeepTheDraftAndTheOriginalComment() {
        TestRepo repo;
        repo.init();
        const auto store = je::openCheckpointStore(repo.context(), store_.path(), nullptr);
        QVERIFY(store.isValid());
        QFile saved(store.folder + "/comments.json");
        const QByteArray original = R"([{"id":2147483647,"path":"example.txt","text":"Original"}])";
        QVERIFY(saved.open(QIODevice::WriteOnly));
        QCOMPARE(saved.write(original), original.size());
        saved.close();
        Fixture fixture(store_.path(), repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(fixture.panel.hasShownDifference(), kTimeoutMs);
        QSignalSpy issues(&fixture.comments, &je::ReviewCommentStore::problem);
        fixture.press(Qt::Key_C);
        auto* edit = fixture.panel.findChild<QPlainTextEdit*>("reviewCommentEdit");
        QVERIFY(edit && edit->isVisible());
        edit->setPlainText("Unsent comment");
        QTest::keyClick(edit, Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(issues.size(), 1);
        QVERIFY(edit->isVisible());
        QCOMPARE(edit->toPlainText(), QString("Unsent comment"));
        fixture.comments.addFromPullRequest({{.path = "a", .source = "new"}});
        QCOMPARE(issues.size(), 2);
        QCOMPARE(fixture.comments.openCount(), 1);
        QCOMPARE(fixture.comments.comments().first().text, QString("Original"));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), original);
    }

    void imagesAreShownBeforeAndAfter() {
        TestRepo repo;
        repo.init();
        repo.git({"checkout", "--", "."});
        for (const char* name : {"changed.png", "deleted.png"}) {
            QFile file(repo.dir.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(picture({64, 32}, Qt::red));
        }
        repo.git({"add", "."});
        repo.git({"commit", "-qm", "images"});
        QVERIFY(QFile::remove(repo.dir.filePath("deleted.png")));
        for (const char* name : {"added.png", "changed.png"}) {
            QFile file(repo.dir.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(picture({3000, 2000}, Qt::blue));
        }
        Fixture fixture(store_.path(), repo.dir.path());
        const auto shown = [&fixture] {
            const auto views = fixture.panel.findChildren<je::ImageComparison*>();
            const auto found = std::find_if(views.cbegin(), views.cend(), [](const je::ImageComparison* view) { return view->isVisible(); });
            return found == views.cend() ? nullptr : *found;
        };
        QTRY_VERIFY_WITH_TIMEOUT(shown() != nullptr, kTimeoutMs);
        QCOMPARE(fixture.panel.review().files.size(), 3);
        QCOMPARE(shown()->findChildren<je::ImageViewer*>().size(), 1);
        QVERIFY(fixture.shows("The image did not exist before."));
        fixture.press(Qt::Key_N);
        QTRY_VERIFY_WITH_TIMEOUT(shown() != nullptr && shown()->findChildren<je::ImageViewer*>().size() == 2, kTimeoutMs);
        auto* before = shown()->findChild<je::ImageViewer*>("imageBefore");
        auto* after = shown()->findChild<je::ImageViewer*>("imageAfter");
        QTRY_COMPARE_WITH_TIMEOUT(before->imageSize(), QSize(64, 32), kTimeoutMs);
        QTRY_COMPARE_WITH_TIMEOUT(after->imageSize(), QSize(3000, 2000), kTimeoutMs);
        before->actualSize();
        before->zoomBy(2.0);
        QCOMPARE(after->zoom(), 2.0);
        after->actualSize();
        QCOMPARE(before->zoom(), 1.0);
        fixture.press(Qt::Key_N);
        QTRY_VERIFY_WITH_TIMEOUT(fixture.shows("The image was deleted."), kTimeoutMs);
        fixture.press(Qt::Key_M);
        QCOMPARE(fixture.panel.unseenCount(), 2);
    }
};

QTEST_MAIN(TestReviewView)
#include "test_review_view.moc"
