#include "core/GitRepository.h"
#include "ui/CodeEditor.h"
#include "ui/GitExtras.h"
#include "ui/CompareDialog.h"
#include "ui/DiffView.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QListView>
#include <QTableView>
#include <QTemporaryDir>

#include <QMenu>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QTextBlock>
#include <QTextLayout>
#include <QToolButton>
#include <QtTest>

namespace {

void writeFile(const QString& path, const QByteArray& data) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(data), data.size());
}

QByteArray contents(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

}  // namespace

class TestDiffView : public QObject {
    Q_OBJECT

private slots:
    void applyOneBlockAndUndo() {
        je::DiffView pane(nullptr, "A", "one\nx\ntwo\ny", "B", "one\nold\ntwo\nlast", je::DiffView::Mode::Draft);
        pane.show();
        auto* accept = pane.findChild<QPushButton*>("acceptLeft");
        auto* right = pane.rightEditor();
        QTRY_VERIFY(accept->isEnabled());
        right->setFocus();
        QTRY_VERIFY(right->hasFocus());
        QTest::keyClick(right, Qt::Key_R, Qt::ControlModifier | Qt::AltModifier);
        QCOMPARE(pane.draftText(), QString("one\nx\ntwo\nlast"));
        right->undo();
        QCOMPARE(pane.draftText(), QString("one\nold\ntwo\nlast"));
    }

    void handleAddedOrRemovedLinesAndPreserveWhitespace() {
        je::DiffView pane(nullptr, "left", "a\nx\u00a0y\ntail\n", "right", "a\ntail", je::DiffView::Mode::Draft);
        auto* accept = pane.findChild<QPushButton*>("acceptLeft");
        QTRY_VERIFY(accept->isEnabled());
        accept->click();
        QCOMPARE(pane.draftText(), QString("a\nx\u00a0y\ntail"));
        QVERIFY(!accept->isEnabled());
        pane.rightEditor()->setPlainText("a\nx\u00a0y\ntail\nextra\n");
        auto* right = pane.rightEditor();
        QTextCursor cursor(right->document()->findBlockByNumber(3));
        right->setTextCursor(cursor);
        QTRY_VERIFY(accept->isEnabled());
        accept->click();
        QCOMPARE(pane.draftText(), QString("a\nx\u00a0y\ntail\n"));
    }

    void stagedChangesAreUndoableAndDoNotWriteUntilSave() {
        QTemporaryDir files;
        const QString left = files.filePath("reference.txt");
        const QString right = files.filePath("target.txt");
        writeFile(left, "old\nnext");
        const auto bytes = QByteArray::fromHex("efbbbf") + "new\r\nnext";
        writeFile(right, bytes);
        QWidget parent;
        je::CodeEditor editor;
        QString error;
        QVERIFY(editor.loadFile(right, &error));
        const je::ComparisonHooks hooks{[&editor](const QString&) { return &editor; },
                                        [&editor] { return QList<je::CodeEditor*>{&editor}; }};
        je::showComparison(&parent, je::ComparisonKind::Files, left, right, hooks);
        QTRY_VERIFY(parent.findChild<QPushButton*>("acceptLeft"));
        auto* accept = parent.findChild<QPushButton*>("acceptLeft");
        QTRY_VERIFY(accept->isEnabled());
        accept->click();
        QCOMPARE(editor.currentText(), QString("new\nnext"));
        parent.findChild<QPushButton*>("applyDraft")->click();
        QTRY_COMPARE(editor.currentText(), QString("old\nnext"));
        QCOMPARE(contents(right), bytes);
        QCOMPARE(editor.lineSeparator(), QString("\r\n"));
        QCOMPARE(editor.encodingName(), QString("UTF-8 BOM"));
        editor.undo();
        QCOMPARE(editor.currentText(), QString("new\nnext"));
    }

    void refuseAChangedOrDirtyTarget() {
        QTemporaryDir files;
        const QString left = files.filePath("reference.txt");
        const QString right = files.filePath("target.txt");
        writeFile(left, "before");
        writeFile(right, "after");
        QWidget parent;
        je::CodeEditor editor;
        QString error;
        QVERIFY(editor.loadFile(right, &error));
        int opens = 0;
        const je::ComparisonHooks hooks{[&](const QString&) { ++opens; return &editor; },
                                        [&editor] { return QList<je::CodeEditor*>{&editor}; }};
        je::showComparison(&parent, je::ComparisonKind::Files, left, right, hooks);
        QTRY_VERIFY(parent.findChild<QPushButton*>("acceptLeft"));
        auto* accept = parent.findChild<QPushButton*>("acceptLeft");
        QTRY_VERIFY(accept->isEnabled());
        accept->click();
        editor.insertPlainText("unsaved ");
        auto* apply = parent.findChild<QPushButton*>("applyDraft");
        apply->click();
        QTRY_VERIFY(apply->isEnabled());
        QCOMPARE(opens, 0);
        QCOMPARE(editor.currentText(), QString("unsaved after"));
        editor.undo();
        writeFile(right, "other");
        apply->click();
        QTRY_VERIFY(apply->isEnabled());
        QCOMPARE(opens, 0);
        QCOMPARE(contents(right), QByteArray("other"));
    }

    void selectedAndAllOpenSeparateCopyPreviews() {
        QTemporaryDir left;
        QTemporaryDir right;
        writeFile(left.filePath("a"), "a");
        writeFile(left.filePath("b"), "new");
        writeFile(right.filePath("b"), "old");
        QWidget parent;
        je::showComparison(&parent, je::ComparisonKind::Folders, left.path(), right.path(), {});
        auto* table = parent.findChild<QTableView*>();
        QVERIFY(table);
        QTRY_COMPARE(table->model()->rowCount(), 2);
        table->window()->activateWindow();
        table->setFocus();
        QTRY_VERIFY(table->hasFocus());
        QCOMPARE(table->selectionModel()->selectedRows().size(), 1);
        QTest::keyClick(table, Qt::Key_Return);
        QTRY_VERIFY(parent.findChild<QDialog*>("confirmCopies"));
        auto* preview = parent.findChild<QDialog*>("confirmCopies");
        QCOMPARE(preview->findChild<QListView*>()->model()->rowCount(), 1);
        preview->reject();
        QTRY_VERIFY(!parent.findChild<QDialog*>("confirmCopies"));
        QVERIFY(!QFileInfo::exists(right.filePath("a")));
        QCOMPARE(contents(right.filePath("b")), QByteArray("old"));
        table->window()->activateWindow();
        table->setFocus();
        QTRY_VERIFY(table->hasFocus());
        QTest::keyClick(table, Qt::Key_Return, Qt::ControlModifier);
        QTRY_VERIFY(parent.findChild<QDialog*>("confirmCopies"));
        preview = parent.findChild<QDialog*>("confirmCopies");
        QCOMPARE(preview->findChild<QListView*>()->model()->rowCount(), 2);
        QCOMPARE(contents(right.filePath("b")), QByteArray("old"));
        preview->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        QTRY_COMPARE(contents(right.filePath("b")), QByteArray("new"));
        QCOMPARE(contents(right.filePath("a")), QByteArray("a"));
        QTRY_VERIFY(table->isEnabled());
        QCOMPARE(table->model()->rowCount(), 0);
    }

    void gitRollbackRejectsCoarseOrMissingRevisions() {
        const QString git = QStandardPaths::findExecutable("git");
        if (git.isEmpty()) {
            QSKIP("Git unavailable");
        }
        QTemporaryDir dir;
        const auto run = [&dir, &git](const QStringList& args) {
            return QProcess::execute(git, QStringList{"-C", dir.path(), "-c", "user.name=Test", "-c",
                                                     "user.email=test@example.invalid", "-c", "commit.gpgsign=false"} + args) == 0;
        };
        QVERIFY(run({"init", "-q"}));
        const auto path = dir.filePath("source.txt");
        const QByteArray base = QByteArray("original\n").repeated(1000);
        writeFile(path, base);
        QVERIFY(run({"add", "source.txt"}));
        QVERIFY(run({"commit", "-q", "-m", "Initial"}));
        je::GitRepository repo;
        repo.setProjectRoot(dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(!repo.status().headOid.isEmpty(), 30000);
        QWidget parent;
        je::CodeEditor editor;
        QString error;
        QVERIFY(editor.loadFile(path, &error));
        je::GitExtras extras(&parent, &repo, [&editor] { return &editor; }, [](std::function<void()>) { return false; }, [](const QString&) {});
        QSignalSpy messages(&extras, &je::GitExtras::message);
        const QString changed = QStringLiteral("replacement\n").repeated(1000);
        editor.setPlainText(changed);
        extras.rollbackLines(&editor, 5);
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 1, 30000);
        QCOMPARE(editor.currentText(), changed);
        editor.setPlainText(QString::fromUtf8(base));
        editor.insertPlainText("local ");
        extras.rollbackLines(&editor, 0);
        QTRY_COMPARE_WITH_TIMEOUT(editor.currentText(), QString::fromUtf8(base), 30000);
        editor.setPlainText(QString::fromUtf8(base) + "\nextra");
        extras.rollbackLines(&editor, 1001);
        QTRY_COMPARE_WITH_TIMEOUT(editor.currentText(), QString::fromUtf8(base), 5000);
        editor.setPlainText(QString::fromUtf8(base).chopped(1));
        extras.rollbackLines(&editor, 999);
        QTRY_COMPARE_WITH_TIMEOUT(editor.currentText(), QString::fromUtf8(base), 5000);
        editor.setFilePath(dir.filePath("untracked.txt"));
        extras.rollbackLines(&editor, 0);
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 2, 30000);
        QCOMPARE(editor.currentText(), QString::fromUtf8(base));
    }

    void revisionsRemainReadOnlyButAllowFocusAndSettings() {
        je::DiffView pane(nullptr, "left", "a\nb\nc", "right", "a\nc", je::DiffView::Mode::Revisions);
        pane.show();
        auto* left = pane.findChild<QPlainTextEdit*>("diffLeft");
        auto* right = pane.rightEditor();
        QVERIFY(left->isReadOnly());
        QVERIFY(right->isReadOnly());
        QVERIFY(!pane.findChild<QPushButton*>("acceptLeft")->isVisible());
        QTRY_COMPARE(right->blockCount(), 3);
        QCOMPARE(left->blockCount(), 3);
        right->setFocus();
        QTRY_VERIFY(right->hasFocus());
        QTest::keyClick(right, Qt::Key_Tab, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(left->hasFocus());
        auto* menu = pane.findChild<QToolButton*>()->menu();
        QTest::keyClick(left, Qt::Key_D, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(menu->isVisible());
        menu->close();
        menu->actions().last()->trigger();
        QCOMPARE(right->lineWrapMode(), QPlainTextEdit::WidgetWidth);
        QCOMPARE(left->lineWrapMode(), QPlainTextEdit::WidgetWidth);
    }

    void foldOnlyLongRunsOfUnchangedRows() {
        const QString context = QStringLiteral("same\n").repeated(10);
        je::DiffView pane(nullptr, "A", "old\n" + context + "gone", "B", "new\n" + context + "end", je::DiffView::Mode::Revisions);
        pane.useExternalNavigation(0);
        pane.resize(800, 500);
        pane.show();
        auto* left = pane.findChild<QPlainTextEdit*>("diffLeft");
        auto* right = pane.rightEditor();
        QTRY_COMPARE(pane.currentHunk(), 0);
        QCOMPARE(right->document()->lineCount(), 12);
        pane.setFoldUnchanged(true);
        for (auto* view : {left, right}) {
            QCOMPARE(view->blockCount(), 12);
            QCOMPARE(view->document()->lineCount(), 9);
            QVERIFY(view->document()->findBlockByNumber(3).isVisible());
            QVERIFY(!view->document()->findBlockByNumber(5).isVisible());
            QVERIFY(view->document()->findBlockByNumber(8).isVisible());
        }
        auto* button = left->findChild<QToolButton*>("expandDiffLines");
        QVERIFY(button && button->isVisible());
        QCOMPARE(button->text(), QString("Expand 4 lines"));
        right->setLineWrapMode(QPlainTextEdit::WidgetWidth);
        QVERIFY(!right->document()->findBlockByNumber(5).isVisible());
        button->click();
        QCOMPARE(left->document()->lineCount(), 12);
        QCOMPARE(right->document()->lineCount(), 12);
        pane.selectHunk(1);
        QCOMPARE(pane.rightLineAtCursor(), 11);
    }

    void paintingFoldedContextSkipsHiddenText() {
        const QString context = QStringLiteral("unchanged\n").repeated(10000);
        je::DiffView pane(nullptr, "A", "a\n" + context + "b", "B", "x\n" + context + "y", je::DiffView::Mode::Revisions);
        pane.useExternalNavigation(0);
        pane.resize(800, 500);
        pane.show();
        QTRY_COMPARE(pane.currentHunk(), 0);
        pane.setFoldUnchanged(true);
        auto* view = pane.rightEditor();
        QVERIFY(!view->grab().isNull());
        const auto middle = view->document()->findBlockByNumber(5000);
        QVERIFY(!middle.isVisible());
        QCOMPARE(middle.layout()->lineCount(), 0);
        pane.showRightLine(5000);
        QVERIFY(middle.isVisible());
        QCOMPARE(pane.rightLineAtCursor(), 5000);
    }

    void foldedRowsRetainCommentCoordinatesAfterDeletion() {
        const QString context = QStringLiteral("same\n").repeated(30);
        je::DiffView pane(nullptr, "A", "removed\n" + context + "old", "B", context + "new", je::DiffView::Mode::Revisions);
        pane.useExternalNavigation(0);
        pane.setFoldUnchanged(true);
        auto* right = pane.rightEditor();
        QTRY_COMPARE(pane.currentHunk(), 0);
        QVERIFY(pane.selectedLines()->deleted);
        QCOMPARE(pane.selectedLines()->text, QString("removed"));
        const auto row = [right](int index) { return right->document()->findBlockByNumber(index); };
        QVERIFY(!row(15).isVisible());
        pane.showRightLine(14);
        QVERIFY(row(15).isVisible());
        QCOMPARE(pane.selectedLines()->number, 14);
        pane.setFoldUnchanged(false);
        pane.setCommented({8});
        pane.setHinted({22});
        pane.setFoldUnchanged(true);
        QVERIFY(row(9).isVisible());
        QVERIFY(row(15).isVisible());
        QVERIFY(row(23).isVisible());
        pane.setFoldUnchanged(false);
        pane.setCommented({});
        pane.setHinted({});
        pane.selectHunk(0);
        pane.setFoldUnchanged(true);
        QVERIFY(!row(15).isVisible());
        QTextCursor range(row(2));
        range.setPosition(row(29).position(), QTextCursor::KeepAnchor);
        right->setTextCursor(range);
        QVERIFY(row(15).isVisible());
        QCOMPARE(pane.selectedLines()->number, 1);
        QCOMPARE(pane.selectedLines()->count, 27);
    }

    void shortGapsAndDraftsStayVisible() {
        const QString context = QStringLiteral("same\n").repeated(9);
        je::DiffView pane(nullptr, "A", "old\n" + context + "gone", "B", "new\n" + context + "end", je::DiffView::Mode::Revisions);
        pane.useExternalNavigation(0);
        pane.setFoldUnchanged(true);
        QTRY_COMPARE(pane.currentHunk(), 0);
        QCOMPARE(pane.rightEditor()->document()->lineCount(), 11);

        const QString draft = "new\n" + context + context + "end";
        je::DiffView edit(nullptr, "A", "old\n" + context + context + "gone", "B", draft, je::DiffView::Mode::Draft);
        edit.setFoldUnchanged(true);
        QTRY_COMPARE(edit.currentHunk(), 0);
        QCOMPARE(edit.draftText(), draft);
        QCOMPARE(edit.rightEditor()->document()->lineCount(), 20);
    }
};

QTEST_MAIN(TestDiffView)
#include "test_diff_view.moc"
