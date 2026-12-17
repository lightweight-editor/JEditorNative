#include "core/BackgroundTasks.h"
#include "core/BreakpointStore.h"
#include "core/Emmet.h"
#include "core/PluginFiles.h"
#include "core/TextTransforms.h"
#include "ui/CodeEditor.h"
#include "ui/EditingTools.h"
#include "ui/MacroRecorder.h"
#include "ui/PluginCommands.h"
#include "ui/SnippetController.h"
#include "ui/TextActions.h"
#include "ui/UsageHighlighter.h"

#include <QFile>
#include <QMainWindow>
#include <QScopeGuard>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QtConcurrentRun>
#include <QtTest>

namespace {

void placeCursor(je::CodeEditor& editor, int position) {
    QTextCursor cursor = editor.textCursor();
    cursor.setPosition(position);
    editor.setTextCursor(cursor);
}

QString writeFile(const QTemporaryDir& dir, const QString& name, const QByteArray& bytes) {
    QFile file(dir.filePath(name));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(bytes);
    }
    return dir.filePath(name);
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

}  // namespace

class TestEditingTools : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void htmlTabExpandsIndentedChildrenAndUndoesOnce() {
        je::CodeEditor editor;
        editor.setLanguage("html");
        editor.setIndentWidth(2);
        new je::SnippetController(&editor);
        const QString abbreviation = "  ul#items>li.item.active*2";
        editor.setPlainText(abbreviation);
        placeCursor(editor, static_cast<int>(abbreviation.size()));
        QTest::keyClick(&editor, Qt::Key_Tab);
        const QString expected = "  <ul id=\"items\">\n    <li class=\"item active\"></li>\n    <li class=\"item active\"></li>\n  </ul>";
        QCOMPARE(editor.toPlainText(), expected);
        QCOMPARE(editor.textCursor().position(), static_cast<int>(expected.indexOf("</li>")));
        editor.undo();
        QCOMPARE(editor.toPlainText(), abbreviation);
    }

    void htmlAbbreviationsRespectLimitsAndNormalTab() {
        for (const QString& text : QStringList{"", "   ", "hello", "a b", "p>", "li*0", "ul*20>li*20", "img>div",
                                                "script", "div#x#y", "ul*2>li#x", "<p>div"}) {
            QVERIFY2(!je::expandHtmlLine(text, "  "), qPrintable(text));
        }
        const auto expansion = je::expandHtmlLine(".card>br", "\t");
        QVERIFY(expansion.has_value());
        QCOMPARE(expansion->text, QString("<div class=\"card\">\n\t<br>\n</div>"));
        je::CodeEditor editor;
        editor.setLanguage("html");
        editor.setIndentWidth(4);
        editor.setPlainText("div text");
        placeCursor(editor, 3);
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.toPlainText(), QString("div  text"));
        editor.setLanguage("python");
        editor.setPlainText("div");
        placeCursor(editor, 3);
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.toPlainText(), QString("div "));
    }

    void emmetTabExpandsOnlySupportedStylesheetsAndUndoesOnce() {
        for (const auto& language : QStringList{"css", "scss", "less"}) {
            je::CodeEditor editor;
            editor.setLanguage(language);
            new je::SnippetController(&editor);
            const QString abbreviation = "  m10-20+p0-1rem+w100p+df+bgc#e3!";
            editor.setPlainText(abbreviation);
            placeCursor(editor, static_cast<int>(abbreviation.size()));
            QTest::keyClick(&editor, Qt::Key_Tab);
            QCOMPARE(editor.toPlainText(), QString("  margin: 10px 20px;\n  padding: 0 1rem;\n  width: 100%;\n"
                                                   "  display: flex;\n  background-color: #e3e3e3 !important;"));
            QCOMPARE(editor.textCursor().position(), editor.toPlainText().size());
            editor.undo();
            QCOMPARE(editor.toPlainText(), abbreviation);
        }
        je::CodeEditor editor;
        editor.setLanguage("css");
        editor.setIndentWidth(2);
        for (const auto& code : QStringList{"padding: 0;", "not-valid", "m1+oops", "m1-2-3-4-5", ".test", "c#invalid"}) {
            editor.setPlainText(code);
            placeCursor(editor, static_cast<int>(code.size()));
            QTest::keyClick(&editor, Qt::Key_Tab);
            QCOMPARE(editor.toPlainText().trimmed(), code);
        }
    }

    void reloadingTemplatesPublishesOnlyTheLatestSnapshot() {
        auto& library = je::SnippetLibrary::instance();
        auto userBody = [&] {
            for (const auto& snippet : library.forLanguage("python")) {
                if (snippet.trigger == "priced") {
                    return snippet.body;
                }
            }
            return QString();
        };
        writeFile(config_, "snippets.json", R"je([{"trigger":"priced","body":"old","language":"python"}])je");
        library.reload();
        QVERIFY(userBody().isEmpty());
        writeFile(config_, "snippets.json", R"je([{"trigger":"priced","body":"new","language":"python"}])je");
        emit je::PluginEvents::instance().pluginsChanged(false);
        QTRY_COMPARE(userBody(), QString("new"));
        je::CodeEditor editor;
        editor.setLanguage("python");
        new je::SnippetController(&editor);
        editor.setPlainText("priced");
        placeCursor(editor, 6);
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.toPlainText(), QString("new"));
    }

    void pendingTemplateReadsCanBeCancelledWithoutBlockingTab() {
        auto& library = je::SnippetLibrary::instance();
        auto& tasks = je::BackgroundTasks::instance();
        QTRY_VERIFY(tasks.active().isEmpty());
        QSemaphore started;
        QSemaphore release;
        auto blocker = QtConcurrent::run(je::pluginFilePool(), [&] {
            started.release();
            release.tryAcquire(1, 5000);
        });
        const auto unlock = qScopeGuard([&] {
            release.release();
            blocker.waitForFinished();
        });
        QTRY_VERIFY(started.available() > 0);
        writeFile(config_, "snippets.json", R"je([{"trigger":"iter","body":"edited","language":"python"}])je");
        library.reload();
        je::CodeEditor editor;
        editor.setLanguage("python");
        new je::SnippetController(&editor);
        editor.setPlainText("iter");
        placeCursor(editor, 4);
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.toPlainText(), QString("for item in iterable:\n    pass"));
        QTRY_COMPARE(tasks.active().size(), 1);
        tasks.cancel(tasks.active().first().id);
        release.release();
        QTRY_VERIFY(tasks.active().isEmpty());
        for (const auto& snippet : library.forLanguage("python")) {
            QVERIFY(snippet.body != "edited");
        }
    }

    void tabDoesNotRewriteReadOnlyBuffers() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        auto* controller = new je::SnippetController(&editor);
        editor.setPlainText("iter");
        placeCursor(editor, 4);
        editor.setReadOnly(true);
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.toPlainText(), QString("iter"));
        controller->insert({"iter", "", "oops", "python"});
        QCOMPARE(editor.toPlainText(), QString("iter"));
    }

    void tabExpandsATemplateAndMirrorsFields() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        new je::SnippetController(&editor);
        editor.setPlainText("    iter");
        placeCursor(editor, 8);
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.toPlainText(), QString("    for item in iterable:\n        pass"));
        QCOMPARE(editor.textCursor().selectedText(), QString("item"));
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.textCursor().selectedText(), QString("iterable"));
        QTest::keyClicks(&editor, "rows");
        QCOMPARE(editor.toPlainText(), QString("    for item in rows:\n        pass"));
    }

    void mirroredFieldsFollowTyping() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        auto* controller = new je::SnippetController(&editor);
        controller->insert({"prop", "", "@property\ndef ${1:name}(self):\n    return self._$1$0", "python"});
        QTest::keyClicks(&editor, "size");
        QCOMPARE(editor.toPlainText(), QString("@property\ndef size(self):\n    return self._size"));
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QCOMPARE(editor.toPlainText(), QString("@property\ndef siz(self):\n    return self._siz"));
    }

    void extendSelectionUsesTheSyntaxTreeAndShrinkRetraces() {
        je::CodeEditor editor;
        editor.setLanguage("python");
        editor.setPlainText("value = compute(alpha, beta)\n");
        placeCursor(editor, 18);
        je::text_actions::extendSelection(&editor);
        QCOMPARE(editor.textCursor().selectedText(), QString("alpha"));
        je::text_actions::extendSelection(&editor);
        QCOMPARE(editor.textCursor().selectedText(), QString("alpha, beta"));
        je::text_actions::extendSelection(&editor);
        QCOMPARE(editor.textCursor().selectedText(), QString("(alpha, beta)"));
        je::text_actions::shrinkSelection(&editor);
        QCOMPARE(editor.textCursor().selectedText(), QString("alpha, beta"));
    }

    void transformsApplyToTheSelectionAsOneUndoStep() {
        je::CodeEditor editor;
        editor.setPlainText("b\na\nc");
        je::text_actions::apply(&editor, je::text_actions::Scope::SelectionOrDocument, [](const QString& text) {
            return std::optional<QString>(je::text::sortLines(text, true));
        });
        QCOMPARE(editor.toPlainText(), QString("a\nb\nc"));
        editor.undo();
        QCOMPARE(editor.toPlainText(), QString("b\na\nc"));
        placeCursor(editor, 0);
        je::text_actions::apply(&editor, je::text_actions::Scope::SelectionOrWord,
                                [](const QString&) { return std::optional<QString>(); });
        QCOMPARE(editor.toPlainText(), QString("b\na\nc"));
    }

    void jsonReformatKeepsOrder() {
        je::CodeEditor editor;
        editor.setLanguage("json");
        editor.setPlainText("{\"z\":1,\"a\":2}");
        QVERIFY(je::text_actions::reformatJson(&editor, nullptr));
        QCOMPARE(editor.toPlainText(), QString("{\n    \"z\": 1,\n    \"a\": 2\n}\n"));
    }

    void macrosReplayKeys() {
        je::CodeEditor editor;
        editor.setPlainText("");
        je::MacroRecorder recorder;
        recorder.start({&editor});
        QTest::keyClicks(&editor, "ab");
        QTest::keyClick(&editor, Qt::Key_Return);
        recorder.stop();
        QCOMPARE(recorder.stepCount(), 3);
        recorder.play(&editor);
        QCOMPARE(editor.toPlainText(), QString("ab\nab\n"));
    }

    void usagesAreMarkedLocallyWithoutAServer() {
        je::CodeEditor editor;
        editor.resize(400, 300);
        editor.setPlainText("total = 1\ntotal += 2\nprint(total)\n");
        je::UsageHighlighter highlighter(&editor, nullptr);
        placeCursor(editor, 2);
        QTRY_COMPARE(editor.extraSelections().size(), 4);
    }

    void encodingReloadAndLineSeparatorsReachTheFile() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "big5.txt", QByteArray("\xA4\xA4\xA4\xE5\r\n"));
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QCOMPARE(editor.lineSeparator(), QString("\r\n"));
        QVERIFY(editor.reloadWithEncoding("Big5", nullptr));
        QCOMPARE(editor.currentText(), QString::fromUtf8("中文\n"));
        editor.convertToEncoding("UTF-8");
        editor.setLineSeparator("\n");
        QVERIFY(editor.save(nullptr));
        QCOMPARE(readFile(path), QByteArray("中文\n"));
        editor.convertToEncoding("windows-1252");
        QVERIFY(!editor.save(nullptr));
    }

    void bookmarksFollowEditsAndStateRoundTrips() {
        QTemporaryDir dir;
        const QString path = writeFile(dir, "a.py", "a = 1\nb = 2\nc = 3\n");
        QMainWindow window;
        je::CodeEditor* editor = nullptr;
        je::EditingTools tools(&window, {[&editor] { return editor; }, [&editor] { return QList<je::CodeEditor*>{editor}; },
                                         [](je::CodeEditor*) { return true; }, [](const QString&) {}, [](const QString&) {},
                                         [&dir] { return dir.path(); }});
        je::CodeEditor file;
        editor = &file;
        QVERIFY(file.loadFile(path, nullptr));
        tools.attachEditor(&file, nullptr);
        tools.bookmarks()->toggle(path, 2);
        placeCursor(file, 0);
        file.insertPlainText("new\n");
        QCOMPARE(tools.bookmarks()->lines(path), QList<int>{3});
        placeCursor(file, 6);
        const QVariantMap state = je::EditingTools::editorState(&file);
        je::CodeEditor reopened;
        QVERIFY(reopened.loadFile(path, nullptr));
        reopened.insertPlainText("new\n");
        je::EditingTools::restoreEditorState(&reopened, state);
        QCOMPARE(reopened.textCursor().blockNumber(), 1);
        QCOMPARE(reopened.textCursor().positionInBlock(), 2);
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestEditingTools)
#include "test_editing_tools.moc"
