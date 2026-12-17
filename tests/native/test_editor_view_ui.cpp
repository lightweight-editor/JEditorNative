#include "core/BreakpointStore.h"
#include "core/LanguageServers.h"
#include "ui/Breadcrumbs.h"
#include "ui/CodeEditor.h"
#include "ui/EditorDecorations.h"
#include "ui/EditorLsp.h"
#include "ui/InlayHintsController.h"
#include "ui/LspManager.h"
#include "ui/RunGutter.h"
#include "ui/StickyLines.h"

#include <QFile>
#include <QPointer>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 60000;

QString writeFile(const QTemporaryDir& dir, const QString& name, const QByteArray& text) {
    QFile file(dir.filePath(name));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(text);
    }
    return dir.filePath(name);
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QByteArray longClass() {
    QByteArray text = "class Big:\n    def method(self):\n";
    for (int i = 0; i < 200; ++i) {
        text += "        value = " + QByteArray::number(i) + "\n";
    }
    return text;
}

}  // namespace

class TestEditorViewUi : public QObject {
    Q_OBJECT

private slots:
    void splitViewsShareTheDocumentAndDieWithThePrimary() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "a.py", "x = 1\n");
        auto* primary = new je::CodeEditor;
        QVERIFY(primary->loadFile(path, nullptr));
        QPointer<je::CodeEditor> view = new je::CodeEditor(primary);
        QVERIFY(view->isSecondaryView());
        QCOMPARE(view->filePath(), primary->filePath());
        QCOMPARE(view->syntaxTree(), primary->syntaxTree());
        QTextCursor cursor(view->document());
        cursor.movePosition(QTextCursor::End);
        cursor.insertText("y = 2\n");
        QCOMPARE(primary->currentText(), QString("x = 1\ny = 2\n"));
        // 從檢視存檔就是存主要編輯器的文件 / Saving from the view saves the primary's document.
        QVERIFY(view->save(nullptr));
        QCOMPARE(readFile(path), QByteArray("x = 1\ny = 2\n"));
        QVERIFY(!primary->changedOnDisk());
        QCOMPARE(primary->secondaryViews().size(), 1);
        delete primary;
        QVERIFY(view.isNull());
    }

    void breakpointsShiftOnceWithASplitView() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "b.py", "a = 1\nb = 2\nc = 3\n");
        je::BreakpointStore store;
        je::CodeEditor primary;
        QVERIFY(primary.loadFile(path, nullptr));
        primary.setBreakpointStore(&store);
        je::CodeEditor view(&primary);
        view.setBreakpointStore(&store);
        store.toggle(primary.filePath(), 2);
        QTextCursor cursor(view.document());
        cursor.insertText("first = 0\n");
        QCOMPARE(store.lines(primary.filePath()), QList<int>{3});
    }

    void runMarkersBecomeTemporaryConfigurations() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "test_app.py", "def test_one():\n    pass\n\nclass TestX:\n    def test_two(self):\n        pass\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        je::RunConfig ran;
        bool debugged = false;
        je::RunGutter gutter(&editor, {[&](const je::RunConfig& config, bool debug) { ran = config; debugged = debug; }, {}});
        QCOMPARE(gutter.markers().size(), 3);
        QVERIFY(editor.runColumnWidth() > 0);
        const je::RunConfig config = gutter.configFor(gutter.markers()[2]);
        QCOMPARE(config.kind, je::RunConfig::Kind::Pytest);
        QCOMPARE(config.target, editor.filePath() + "::TestX::test_two");
        gutter.setEnabled(false);
        QCOMPARE(editor.runColumnWidth(), 0);
        QVERIFY(gutter.markers().isEmpty());
    }

    void breadcrumbsAndStickyLinesFollowTheCaretAndScroll() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "big.py", longClass());
        je::CodeEditor editor;
        editor.resize(600, 300);
        QVERIFY(editor.loadFile(path, nullptr));
        je::EditorDecorations decorations({});
        je::EditorDecor* decor = decorations.attach(&editor, nullptr);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        editor.goTo({150, 0});
        decor->breadcrumbs()->refreshNow();
        QCOMPARE(decor->breadcrumbs()->chain().size(), 2);
        QCOMPARE(decor->breadcrumbs()->chain()[1].name, QString("method"));
        // 導覽列緊貼在文字區底下 / The breadcrumbs sit right under the text area.
        QCOMPARE(decor->breadcrumbs()->geometry().top(), editor.viewport()->geometry().bottom() + 1);
        QVERIFY(decor->breadcrumbs()->isVisible());
        editor.verticalScrollBar()->setValue(100);
        decor->stickyLines()->refreshNow();
        QCOMPARE(decor->stickyLines()->lines(), (QList<int>{0, 1}));
        QVERIFY(decor->stickyLines()->isVisible());
        editor.verticalScrollBar()->setValue(0);
        decor->stickyLines()->refreshNow();
        QVERIFY(decor->stickyLines()->lines().isEmpty());
    }

    void optionsReachEveryEditor() {
        QTemporaryDir dir;
        qputenv("JEDITOR_CONFIG_DIR", dir.path().toUtf8());
        const QString path = writeFile(dir, "c.py", "x = 1\n");
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        je::EditorDecorations decorations({});
        je::EditorDecor* decor = decorations.attach(&editor, nullptr);
        je::EditorViewOptions options = decorations.options();
        const int withNumbers = editor.lineNumberAreaWidth();
        options.showLineNumbers = false;
        options.breadcrumbs = false;
        options.runGutter = false;
        decorations.setOptions(options);
        QVERIFY(editor.lineNumberAreaWidth() < withNumbers);
        QVERIFY(decor->breadcrumbs()->isHidden());
        QVERIFY(QFile::exists(dir.filePath("JEditorNative.ini")));
    }

    void inlayHintsComeFromTheRealServer() {
        if (je::findProgram("basedpyright-langserver", {}).isEmpty()) {
            QSKIP("basedpyright-langserver is not on PATH");
        }
        QTemporaryDir dir;
        const QString path = writeFile(dir, "h.py", "def make():\n    return [1, 2]\n\nvalues = make()\n");
        je::LspManager manager;
        manager.setProjectRoot(dir.path());
        je::CodeEditor editor;
        editor.resize(600, 300);
        QVERIFY(editor.loadFile(path, nullptr));
        je::EditorLsp lsp(&editor, &manager);
        je::InlayHintsController hints(&editor, &lsp);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        QTRY_VERIFY_WITH_TIMEOUT(lsp.supports("inlayHintProvider"), kTimeoutMs);
        hints.requestNow();
        QTRY_VERIFY_WITH_TIMEOUT(!hints.lineText(3).isEmpty() || !hints.lineText(0).isEmpty(), kTimeoutMs);
        QVERIFY2(hints.lineText(3).contains("list") || hints.lineText(0).contains("list"),
                 qPrintable(hints.lineText(0) + " | " + hints.lineText(3)));
    }
};

QTEST_MAIN(TestEditorViewUi)
#include "test_editor_view_ui.moc"
