// 灰字建議：不改文件、復原與存檔狀態，照著打字會縮短，Tab、Ctrl+Right 與 Esc 的行為，以及取消後版面完全還原。
// Grey suggestions: the document, undo history and modified state stay as they are, typing along shortens the text, Tab,
// Ctrl+Right and Esc behave, and dismissing restores the layout.
#include "ui/CodeEditor.h"
#include "ui/InlineSuggestion.h"

#include <QAbstractTextDocumentLayout>
#include <QInputMethodEvent>
#include <QTextBlock>
#include <QTextLayout>
#include <QtTest>

namespace {

const char* const kSource = "def total(values):\n    return len(values)  # count\n\nprint(total([1]))\n";

QString ghost(const je::CodeEditor& editor, int line) {
    return editor.document()->findBlockByNumber(line).layout()->preeditAreaText();
}

}  // namespace

class TestInlineSuggestion : public QObject {
    Q_OBJECT

private:
    std::unique_ptr<je::CodeEditor> editor_;
    je::InlineSuggestion* suggestion_ = nullptr;

    /// 版面在需要時才排，先要求排好再讀 / Lines are laid out on demand, so ask for that before reading them.
    QTextLayout* laidOut(int line) const {
        const QTextBlock block = editor_->document()->findBlockByNumber(line);
        editor_->document()->documentLayout()->blockBoundingRect(block);
        return block.layout();
    }

    void moveTo(int line, int column) {
        QTextCursor cursor(editor_->document()->findBlockByNumber(line));
        cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, column);
        editor_->setTextCursor(cursor);
    }

private slots:
    void init() {
        editor_ = std::make_unique<je::CodeEditor>();
        editor_->setLanguage("python");
        editor_->setPlainText(kSource);
        editor_->resize(600, 400);
        editor_->show();
        QVERIFY(QTest::qWaitForWindowExposed(editor_.get()));
        editor_->document()->setModified(false);
        suggestion_ = je::InlineSuggestion::of(editor_.get());
        QCOMPARE(je::InlineSuggestion::of(editor_.get()), suggestion_);
    }

    void showingAndDismissingLeavesNoTrace() {
        moveTo(1, 11);
        QTextLayout* layout = editor_->document()->findBlockByNumber(1).layout();
        QTRY_VERIFY(!layout->formats().isEmpty());
        const auto formats = layout->formats();
        const qreal width = laidOut(1)->lineAt(0).naturalTextWidth();
        suggestion_->show("sum(values) / ");
        QCOMPARE(ghost(*editor_, 1), QString("sum(values) / "));
        QCOMPARE(editor_->toPlainText(), QString(kSource));
        QVERIFY(!editor_->document()->isModified());
        QVERIFY(!editor_->document()->isUndoAvailable());
        QVERIFY(laidOut(1)->lineAt(0).naturalTextWidth() > width);
        // 原本的顏色都還在，只多了灰字 / Every colour is still there, plus the grey text.
        QCOMPARE(layout->formats().size(), formats.size() + 1);
        QTest::keyClick(editor_.get(), Qt::Key_Escape);
        QVERIFY(ghost(*editor_, 1).isEmpty());
        QCOMPARE(layout->formats(), formats);
        QCOMPARE(laidOut(1)->lineAt(0).naturalTextWidth(), width);
    }

    void severalLinesMakeRoom() {
        moveTo(2, 0);
        suggestion_->show("first = 1\nsecond = 2\nthird = 3");
        QCOMPARE(laidOut(2)->lineCount(), 3);
        QCOMPARE(editor_->blockCount(), 5);
        QTest::keyClick(editor_.get(), Qt::Key_Tab);
        QCOMPARE(editor_->blockCount(), 7);
        QVERIFY(editor_->toPlainText().contains("\nfirst = 1\nsecond = 2\nthird = 3\nprint"));
        for (int line = 0; line < editor_->blockCount(); ++line) {
            QVERIFY(ghost(*editor_, line).isEmpty());
        }
        // 一次復原就移除 / One undo removes it.
        editor_->undo();
        QCOMPARE(editor_->toPlainText(), QString(kSource));
    }

    void wordsAreAcceptedOneByOne() {
        moveTo(2, 0);
        suggestion_->show("answer = 42");
        QTest::keyClick(editor_.get(), Qt::Key_Right, Qt::ControlModifier);
        QCOMPARE(editor_->textCursor().block().text(), QString("answer"));
        QCOMPARE(suggestion_->text(), QString(" = 42"));
        QCOMPARE(ghost(*editor_, 2), QString(" = 42"));
        QTest::keyClick(editor_.get(), Qt::Key_Right, Qt::ControlModifier);
        QCOMPARE(editor_->textCursor().block().text(), QString("answer ="));
        QTest::keyClick(editor_.get(), Qt::Key_Right, Qt::ControlModifier);
        QCOMPARE(editor_->textCursor().block().text(), QString("answer = 42"));
        QVERIFY(suggestion_->text().isEmpty());
        QVERIFY(ghost(*editor_, 2).isEmpty());
    }

    void typingAlongKeepsTheRest() {
        moveTo(2, 0);
        suggestion_->show("value = 1");
        QTest::keyClicks(editor_.get(), "val");
        QCOMPARE(suggestion_->text(), QString("ue = 1"));
        QCOMPARE(ghost(*editor_, 2), QString("ue = 1"));
        QTest::keyClicks(editor_.get(), "x");
        QVERIFY(suggestion_->text().isEmpty());
        QVERIFY(ghost(*editor_, 2).isEmpty());
        QCOMPARE(editor_->textCursor().block().text(), QString("valx"));
    }

    void otherActionsDismissIt_data() {
        QTest::addColumn<int>("action");
        QTest::newRow("new line") << 0;
        QTest::newRow("caret moved") << 1;
        QTest::newRow("click") << 2;
        QTest::newRow("input method") << 3;
        QTest::newRow("text replaced") << 4;
        QTest::newRow("backspace") << 5;
    }

    void otherActionsDismissIt() {
        QFETCH(int, action);
        moveTo(1, 4);
        suggestion_->show("# note ");
        QVERIFY(!ghost(*editor_, 1).isEmpty());
        QInputMethodEvent composing(QStringLiteral("ㄓ"), {});
        switch (action) {
        case 0: QTest::keyClick(editor_.get(), Qt::Key_Return); break;
        case 1: QTest::keyClick(editor_.get(), Qt::Key_Right); break;
        case 2: QTest::mouseClick(editor_->viewport(), Qt::LeftButton, {}, QPoint(5, 5)); break;
        case 3: QCoreApplication::sendEvent(editor_.get(), &composing); break;
        case 4: editor_->setPlainText("new\ntext\n"); break;
        default: QTest::keyClick(editor_.get(), Qt::Key_Backspace); break;
        }
        QVERIFY(suggestion_->text().isEmpty());
        for (int line = 0; line < editor_->blockCount(); ++line) {
            QCOMPARE(ghost(*editor_, line), action == 3 && line == 1 ? QStringLiteral("ㄓ") : QString());
        }
    }

    void tabIndentsAgainWithoutASuggestion() {
        moveTo(2, 0);
        QTest::keyClick(editor_.get(), Qt::Key_Tab);
        QCOMPARE(editor_->textCursor().block().text(), QString("    "));
    }

    void aLateAnswerIsNotShown() {
        moveTo(2, 0);
        const int revision = editor_->textRevision();
        const int position = editor_->textCursor().position();
        QVERIFY(je::InlineSuggestion::offer(editor_.get(), revision, position, "x"));
        QVERIFY(!je::InlineSuggestion::offer(editor_.get(), revision, position + 1, "x"));
        editor_->insertPlainText("y");
        QVERIFY(!je::InlineSuggestion::offer(editor_.get(), revision, position + 1, "x"));
    }

    void screenshot() {
        const QString path = qEnvironmentVariable("JEDITOR_TEST_SCREENSHOT");
        if (path.isEmpty()) {
            QSKIP("only for looking at the result (JEDITOR_TEST_SCREENSHOT)");
        }
        moveTo(1, 11);
        suggestion_->show("sum(values) / ");
        QVERIFY(editor_->grab().save(path));
    }
};

QTEST_MAIN(TestInlineSuggestion)

#include "test_inline_suggestion.moc"
