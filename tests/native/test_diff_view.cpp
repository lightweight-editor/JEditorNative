#include "ui/DiffView.h"

#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextBlock>
#include <QToolButton>
#include <QtTest>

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

    void revisionsRemainReadOnlyButAllowFocusAndSettings() {
        je::DiffView pane(nullptr, "left", "a\nb\nc", "right", "a\nc", je::DiffView::Mode::Revisions);
        pane.show();
        auto* left = pane.findChild<QPlainTextEdit*>("diffLeft");
        auto* right = pane.rightEditor();
        QVERIFY(left->isReadOnly());
        QVERIFY(right->isReadOnly());
        QVERIFY(!pane.findChild<QPushButton*>("acceptLeft")->isVisible());
        QTRY_COMPARE(right->blockCount(), left->blockCount());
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
};

QTEST_MAIN(TestDiffView)
#include "test_diff_view.moc"
