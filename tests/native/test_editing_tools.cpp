#include "core/BackgroundTasks.h"
#include "core/BreakpointStore.h"
#include "core/Emmet.h"
#include "core/LargeFile.h"
#include "core/PluginFiles.h"
#include "core/TextEncodings.h"
#include "core/TextTransforms.h"
#include "ui/CodeEditor.h"
#include "ui/EditingTools.h"
#include "ui/EditorLsp.h"
#include "ui/LspManager.h"
#include "ui/MacroRecorder.h"
#include "ui/PluginCommands.h"
#include "ui/QuickOpenDialog.h"
#include "ui/SnippetController.h"
#include "ui/TextActions.h"
#include "ui/UsageHighlighter.h"

#include <QFile>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QScopeGuard>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QtConcurrentRun>
#include <QtTest>

#include <algorithm>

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

struct TemplateWorkspace {
    QMainWindow window;
    je::CodeEditor* editor = new je::CodeEditor(&window);
    je::EditingTools tools{&window, {[this] { return editor; }, [this] { return QList<je::CodeEditor*>{editor}; },
                                    [](je::CodeEditor*) { return true; }, [](const QString&) {}, [](const QString&) {},
                                    [] { return QString(); }}};

    TemplateWorkspace() {
        window.setCentralWidget(editor);
        editor->setLanguage("python");
        tools.attachEditor(editor, nullptr);
        tools.setCurrentEditor(editor);
        tools.addEditMenuActions(window.menuBar()->addMenu("Edit"));
        window.resize(900, 600);
        window.show();
        editor->setFocus();
    }

    QListWidget* chooseTemplate(const QString& trigger) {
        auto* popup = window.findChild<je::QuickOpenDialog*>();
        if (!popup || !popup->isVisible()) {
            return nullptr;
        }
        auto* options = popup->findChild<QListWidget*>();
        const auto rows = options->findItems(trigger, Qt::MatchExactly);
        if (rows.size() != 1) {
            return nullptr;
        }
        options->setCurrentItem(rows.first());
        return options;
    }

    void accept() {
        auto* popup = window.findChild<je::QuickOpenDialog*>();
        QTest::keyClick(popup->findChild<QLineEdit*>(), Qt::Key_Return);
    }

    void showWrappers() { QTest::keyClick(editor, Qt::Key_J, Qt::ControlModifier | Qt::AltModifier); }
};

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

    void userTemplatesSeparateInsertionAndSurrounding() {
        auto& library = je::SnippetLibrary::instance();
        const QByteArray json = R"je([
            {"trigger":"tag","description":"paired tag","body":"<${1:em}>$SELECTION$</$1>$END$","language":"html"},
            {"trigger":"tag","description":"empty tag","body":"<b>$0</b>","language":"html"},
            {"trigger":"ready","body":"visible"}
        ])je";
        writeFile(config_, "snippets.json", json);
        library.reload();
        const auto ready = [&] {
            const auto snippets = library.forLanguage("html");
            return std::any_of(snippets.cbegin(), snippets.cend(), [](const je::Snippet& item) { return item.trigger == "ready"; });
        };
        QTRY_VERIFY(ready());
        TemplateWorkspace workspace;
        auto& editor = *workspace.editor;
        editor.setLanguage("html");
        editor.setPlainText("$1 & $SELECTION$");
        editor.selectAll();
        QTRY_VERIFY(editor.hasFocus());
        workspace.showWrappers();
        QVERIFY(workspace.chooseTemplate("tag"));
        workspace.accept();
        QCOMPARE(editor.toPlainText(), QString("<em>$1 & $SELECTION$</em>"));
        QCOMPARE(editor.textCursor().selectedText(), QString("em"));
        QTest::keyClicks(&editor, "strong");
        QCOMPARE(editor.toPlainText(), QString("<strong>$1 & $SELECTION$</strong>"));
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.textCursor().position(), editor.toPlainText().size());
        editor.setPlainText("tag");
        placeCursor(editor, 3);
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.toPlainText(), QString("<b></b>"));
    }

    void surroundSelectionWithEditableFieldsAndSingleUndo() {
        TemplateWorkspace workspace;
        auto& editor = *workspace.editor;
        const QString source = "    first('$1')\n    if ok:\n        work()\n";
        editor.setPlainText(source);
        editor.selectAll();
        QTRY_VERIFY(editor.hasFocus());
        workspace.showWrappers();
        QVERIFY(workspace.chooseTemplate("if"));
        QVERIFY(!workspace.chooseTemplate("iter"));
        workspace.accept();
        QCOMPARE(editor.toPlainText(), QString("    if condition:\n        first('$1')\n        if ok:\n            work()\n"));
        QCOMPARE(editor.textCursor().selectedText(), QString("condition"));
        editor.undo();
        QCOMPARE(editor.toPlainText(), source);
        QVERIFY(!editor.findChild<je::SnippetController*>()->isActive());
    }

    void undoingATemplateDoesNotLeaveMirrorsBoundToRestoredText() {
        je::CodeEditor editor;
        editor.setLanguage("html");
        auto* controller = new je::SnippetController(&editor);
        editor.setPlainText("old text");
        editor.selectAll();
        QVERIFY(controller->surround({"tag", "", "<${1:p}>$SELECTION$</$1>", "html"}));
        QCOMPARE(editor.toPlainText(), QString("<p>old text</p>"));
        editor.undo();
        QCOMPARE(editor.toPlainText(), QString("old text"));
        QVERIFY(!controller->isActive());
        editor.selectAll();
        QTest::keyClicks(&editor, "new");
        QCOMPARE(editor.toPlainText(), QString("new"));
    }

    void changedSelectionRejectsAnOpenTemplate() {
        TemplateWorkspace workspace;
        auto& editor = *workspace.editor;
        editor.setPlainText("price");
        editor.selectAll();
        QTRY_VERIFY(editor.hasFocus());
        workspace.showWrappers();
        QVERIFY(workspace.chooseTemplate("print"));
        placeCursor(editor, 0);
        workspace.accept();
        QCOMPARE(editor.toPlainText(), QString("price"));
    }

    void surroundAPartialSelectionWithoutEatingThePrefix() {
        TemplateWorkspace workspace;
        auto& editor = *workspace.editor;
        editor.setPlainText("value = item + other");
        auto cursor = editor.textCursor();
        cursor.setPosition(12);
        cursor.setPosition(8, QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
        QTRY_VERIFY(editor.hasFocus());
        workspace.showWrappers();
        QVERIFY(workspace.chooseTemplate("print"));
        workspace.accept();
        QCOMPARE(editor.toPlainText(), QString("value = print(item) + other"));
        QCOMPARE(editor.textCursor().position(), 19);
    }

    void noSelectionDoesNotReplaceTextOrOpenASurroundPicker() {
        TemplateWorkspace workspace;
        workspace.editor->setPlainText("value = item");
        QTRY_VERIFY(workspace.editor->hasFocus());
        workspace.showWrappers();
        QVERIFY(!workspace.window.findChild<je::QuickOpenDialog*>());
        QCOMPARE(workspace.editor->toPlainText(), QString("value = item"));
    }

    void replacingTheSelectedTextWithAnEquallyLongEditRejectsAnOpenTemplate() {
        TemplateWorkspace workspace;
        auto& editor = *workspace.editor;
        editor.setPlainText("price");
        editor.selectAll();
        QTRY_VERIFY(editor.hasFocus());
        workspace.showWrappers();
        QVERIFY(workspace.chooseTemplate("print"));
        editor.insertPlainText("count");
        editor.selectAll();
        workspace.accept();
        QCOMPARE(editor.toPlainText(), QString("count"));
    }

    void templateInsertionStillCompletesTriggersAfterTheSurroundMenuIsInstalled() {
        TemplateWorkspace workspace;
        auto& editor = *workspace.editor;
        editor.setPlainText("  ite");
        placeCursor(editor, 5);
        QTRY_VERIFY(editor.hasFocus());
        QTest::keyClick(&editor, Qt::Key_J, Qt::ControlModifier);
        QVERIFY(workspace.chooseTemplate("iter"));
        QVERIFY(!workspace.chooseTemplate("print"));
        workspace.accept();
        QCOMPARE(editor.toPlainText(), QString("  for item in iterable:\n      pass"));
        QCOMPARE(editor.textCursor().selectedText(), QString("item"));
    }

    void pluginChangesInvalidatePendingChoices() {
        TemplateWorkspace workspace;
        auto& editor = *workspace.editor;
        editor.setPlainText("item");
        editor.selectAll();
        QTRY_VERIFY(editor.hasFocus());
        workspace.showWrappers();
        QVERIFY(workspace.chooseTemplate("print"));
        QPointer<je::QuickOpenDialog> popup = workspace.window.findChild<je::QuickOpenDialog*>();
        QVERIFY(popup);
        emit je::PluginEvents::instance().pluginsChanged(false);
        QTRY_VERIFY(!popup || !popup->isVisible());
        QCOMPARE(editor.toPlainText(), QString("item"));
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

    void readOnlyEditorsRejectTextActions() {
        je::CodeEditor editor;
        editor.setPlainText("1b");
        editor.setReadOnly(true);
        je::text_actions::incrementNumber(&editor, 1);
        QCOMPARE(editor.currentText(), QString("1b"));
        je::text_actions::apply(&editor, je::text_actions::Scope::SelectionOrDocument,
                                [](const QString& text) { return text.toUpper(); });
        QCOMPARE(editor.currentText(), QString("1b"));
        QVERIFY(!editor.document()->isModified());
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

    void jsonFormattingYieldsAndKeepsLaterEdits() {
        je::LspManager manager;
        je::CodeEditor editor;
        editor.setLanguage("json");
        const QString original = "{\"b\": 1,\"a\":[2,3]}";
        editor.setPlainText(original);
        je::EditorLsp link(&editor, &manager);
        link.format();
        QCOMPARE(editor.currentText(), original);
        editor.insertPlainText(" ");
        QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
        QCOMPARE(editor.currentText(), " " + original);
        link.format();
        QTRY_COMPARE(editor.currentText(), QString("{\n  \"b\": 1,\n  \"a\": [\n    2,\n    3\n  ]\n}\n"));
        editor.undo();
        QCOMPARE(editor.currentText(), " " + original);
    }

    void cancellationAndPathChangesDiscardFormatResults() {
        je::LspManager manager;
        je::CodeEditor editor;
        editor.setLanguage("jsonc");
        const QString original = "{\"field\":42,// memo\n}";
        editor.setPlainText(original);
        je::EditorLsp link(&editor, &manager);
        auto& tasks = je::BackgroundTasks::instance();
        link.format();
        QVERIFY(!tasks.active().isEmpty());
        tasks.cancel(tasks.active().constLast().id);
        QTRY_VERIFY(tasks.active().isEmpty());
        QCOMPARE(editor.currentText(), original);
        link.format();
        editor.setFilePath("changed.jsonc");
        QTRY_VERIFY(tasks.active().isEmpty());
        QCOMPARE(editor.currentText(), original);
        link.format();
        QTRY_VERIFY(editor.currentText().contains("\n  \"field\": 42,"));
        QVERIFY(editor.currentText().contains("// memo"));
    }

    void invalidJsonNeverReplacesTheBuffer() {
        je::LspManager manager;
        je::CodeEditor editor;
        editor.setLanguage("json");
        je::EditorLsp link(&editor, &manager);
        QSignalSpy messages(&link, &je::EditorLsp::message);
        for (const auto* text : {"[12 34]", "{\n\"a\": true,}", "/* memo */ null"}) {
            editor.setPlainText(text);
            link.format();
            QTRY_VERIFY(!messages.isEmpty());
            messages.clear();
            QCOMPARE(editor.currentText(), QString::fromUtf8(text));
            QVERIFY(!editor.document()->isModified());
        }
    }

    void largeFormattedTextIsAppliedInSlicesAsOneUndoStep() {
        je::LspManager manager;
        je::CodeEditor editor;
        editor.setLanguage("json");
        editor.setIndentWidth(4);
        const QString original = "[" + QString("{\"a\":1,\"b\":[3,4]},\n").repeated(3000) + "null]";
        editor.setPlainText(original);
        je::EditorLsp link(&editor, &manager);
        int ticks = 0;
        QTimer spin;
        connect(&spin, &QTimer::timeout, &editor, [&] {
            if (editor.isLoading()) {
                ++ticks;
            }
        });
        spin.start(0);
        link.format();
        QCOMPARE(editor.currentText(), original);
        QTRY_VERIFY_WITH_TIMEOUT(!editor.isLoading() && editor.currentText().endsWith("    null\n]\n"), 10000);
        spin.stop();
        QVERIFY(ticks > 0);
        QVERIFY(!editor.isReadOnly());
        QVERIFY(editor.document()->isModified());
        editor.undo();
        QCOMPARE(editor.currentText(), original);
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

    void pendingUsageHighlightSurvivesSwitchToLargeFileMode() {
        QTemporaryDir dir;
        const auto path = writeFile(dir, "values.txt", "total = 1\n");
        je::LspManager manager;
        je::CodeEditor editor;
        editor.resize(400, 300);
        QVERIFY(editor.loadFile(path, nullptr));
        auto* lsp = new je::EditorLsp(&editor, &manager);
        QPointer<je::EditorLsp> retired(lsp);
        connect(&editor, &je::CodeEditor::largeFileModeEntered, lsp, &QObject::deleteLater);
        je::UsageHighlighter highlighter(&editor, lsp);
        editor.replaceAllText(QStringLiteral("total = 1\ntotal += 2\nprint(total)\n")
                              + (QString(63, u'0') + u'\n').repeated(je::kLanguageFeatureChars / 64));
        placeCursor(editor, 2);
        QVERIFY(editor.save(nullptr));
        QTRY_VERIFY(retired.isNull());
        QTRY_COMPARE(editor.extraSelections().size(), 4);
        QTRY_VERIFY(!editor.isSaving());
    }

    void encodingReloadAndLineSeparatorsReachTheFile() {
        // macOS 的 Qt 沒有 ICU，只認得 UTF 與 Latin-1；選單會停用 Big5，這裡也就略過
        // Qt on macOS has no ICU and knows only UTF and Latin-1; the menu disables Big5, so skip here too.
        if (!je::isEncodingAvailable("Big5")) {
            QSKIP("Qt on this platform has no Big5 codec");
        }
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
