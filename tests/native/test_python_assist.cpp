#include "ui/CodeEditor.h"
#include "ui/PythonTypingAssist.h"

#include <QtTest>

namespace {

void placeAtEnd(je::CodeEditor& editor) {
    QTextCursor cursor = editor.textCursor();
    cursor.movePosition(QTextCursor::End);
    editor.setTextCursor(cursor);
}

}  // namespace

class TestPythonAssist : public QObject {
    Q_OBJECT

private slots:
    void selfIsAddedToMethodsInAClass() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        new je::PythonTypingAssist(&editor);
        editor.setPlainText("class A:\n    def run");
        placeAtEnd(editor);
        QTest::keyClicks(&editor, "(");
        QCOMPARE(editor.toPlainText(), QString("class A:\n    def run(self)"));
        editor.setPlainText("def run");
        placeAtEnd(editor);
        QTest::keyClicks(&editor, "(");
        QCOMPARE(editor.toPlainText(), QString("def run()"));
    }

    void enterAfterTripleQuotesBuildsTheDocstring() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        new je::PythonTypingAssist(&editor);
        editor.setPlainText("def f(a):\n    \"\"\"\n    return a\n");
        QTextCursor cursor = editor.textCursor();
        cursor.setPosition(17);
        editor.setTextCursor(cursor);
        QTest::keyClick(&editor, Qt::Key_Return);
        QCOMPARE(editor.toPlainText(), QString("def f(a):\n    \"\"\"\n    \n    :param a:\n    :return:\n    \"\"\"\n    return a\n"));
        QCOMPARE(editor.textCursor().position(), 22);
    }
};

QTEST_MAIN(TestPythonAssist)
#include "test_python_assist.moc"
