#include "ui/CodeEditor.h"
#include "ui/CodeVisionLayout.h"
#include "ui/EditorDecorations.h"

#include <QScrollBar>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QtTest>

namespace {

void checkCursor(je::CodeEditor* editor, int line) {
    const auto block = editor->document()->findBlockByNumber(line);
    const auto rect = editor->cursorRect(QTextCursor(block));
    QCOMPARE(editor->cursorForPosition(rect.center()).blockNumber(), line);
}

}  // namespace

class TestCodeVision : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(settings_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", settings_.path().toUtf8());
    }

    void headersReserveSpaceWithoutChangingTextOrUndo() {
        je::CodeEditor editor;
        auto* layout = dynamic_cast<je::CodeVisionLayout*>(editor.document()->documentLayout());
        QVERIFY(layout);
        editor.setPlainText("first\ndef greet():\n    pass\n");
        editor.resize(500, 300);
        editor.show();
        const auto source = editor.currentText();
        const auto revision = editor.textRevision();
        const auto definition = QTextCursor(editor.document()->findBlockByNumber(1));
        const int y = editor.cursorRect(definition).top();
        const int gap = editor.fontMetrics().height();
        layout->setHeaders({1}, gap);
        QCOMPARE(editor.cursorRect(definition).top(), y + gap);
        auto* split = new je::CodeEditor(&editor, nullptr);
        split->resize(500, 300);
        split->show();
        QCOMPARE(split->cursorRect(definition).top(), y + gap);
        checkCursor(&editor, 1);
        checkCursor(split, 1);
        checkCursor(split, 2);
        layout->setHeaders({}, 0);
        QCOMPARE(editor.cursorRect(definition).top(), y);
        QCOMPARE(editor.currentText(), source);
        QCOMPARE(editor.textRevision(), revision);
        QVERIFY(!editor.document()->isUndoAvailable());
        QVERIFY(!editor.document()->isModified());
    }

    void scrollingKeepsEachCaretAndTheLastLineReachable() {
        je::CodeEditor editor;
        auto* layout = dynamic_cast<je::CodeVisionLayout*>(editor.document()->documentLayout());
        QVERIFY(layout);
        editor.resize(500, 260);
        editor.setPlainText(QString("def f():\n    pass\n").repeated(100));
        editor.show();
        QSet<int> headers;
        for (int i = 0; i < editor.blockCount(); i += 2) {
            headers.insert(i);
        }
        layout->setHeaders(headers, editor.fontMetrics().height());
        auto* scroll = editor.verticalScrollBar();
        scroll->setValue(64);
        for (int line = 64; line <= 68; ++line) {
            checkCursor(&editor, line);
        }
        editor.goTo({editor.blockCount() - 1, 0});
        QCoreApplication::processEvents();
        QVERIFY(editor.viewport()->rect().contains(editor.cursorRect().center()));
        layout->setHeaders({}, 0);
        editor.goTo({0, 0});
        checkCursor(&editor, 0);
        checkCursor(&editor, 1);
    }

    void hiddenEditorsDoNotComputeMethodSeparators() {
        je::EditorDecorations settings({});
        auto options = settings.options();
        options.methodSeparators = true;
        options.spelling = false;
        options.injections = false;
        settings.setOptions(options);
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText("@decorate\ndef f():\n    pass\nclass C:\n    def method(self): pass");
        auto* decor = settings.attach(&editor, nullptr);
        QVERIFY(decor->separatorLines().isEmpty());
        editor.show();
        QTRY_COMPARE(decor->separatorLines(), QList<int>({0, 3, 4}));
        editor.hide();
        QVERIFY(decor->separatorLines().isEmpty());
    }

private:
    QTemporaryDir settings_;
};

QTEST_MAIN(TestCodeVision)
#include "test_code_vision.moc"
