#include "core/BreakpointStore.h"
#include "ui/CodeEditor.h"
#include "ui/FoldingController.h"
#include "ui/MarkdownPane.h"
#include "ui/MultiCursor.h"
#include "ui/NavigationActions.h"

#include <QAction>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QFile>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QtTest>

namespace {

// 一個主視窗、一個編輯器與接好的導覽動作 / A window, one editor and the navigation actions wired to it.
class Fixture {
public:
    Fixture() : editor_(new je::CodeEditor(&window_)), bookmarks_(new je::BreakpointStore(&window_)) {
        window_.setCentralWidget(editor_);
        je::NavigationActions::Hooks hooks;
        hooks.currentEditor = [this] { return editor_; };
        hooks.editors = [this] { return QList<je::CodeEditor*>{editor_}; };
        hooks.lspFor = [](je::CodeEditor*) { return nullptr; };
        hooks.openFile = [this](const QString& path) {
            openedFile = path;
            return editor_;
        };
        hooks.openLocation = [this](const QString&, const je::LspPosition& position) { editor_->goTo(position); };
        hooks.projectRoot = [] { return QString(); };
        hooks.fileIndex = [] { return nullptr; };
        hooks.recentFiles = [] { return QStringList(); };
        hooks.menuActions = [] { return QList<QAction*>(); };
        hooks.showPanel = [](QWidget*) {};
        hooks.selectInProject = [](const QString&) {};
        hooks.openTerminalAt = [](const QString&) {};
        hooks.showCommitPanel = [] {};
        hooks.closeEditor = [](je::CodeEditor*) {};
        hooks.recordPlace = [] {};
        hooks.bookmarks = [this] { return bookmarks_; };
        actions_ = new je::NavigationActions(&window_, std::move(hooks));
        actions_->addNavigateMenuActions(&menu_);
        actions_->addEditMenuActions(&menu_);
        actions_->addCodeMenuActions(&menu_);
        actions_->addViewMenuActions(&menu_);
        actions_->attachEditor(editor_);
    }

    QString openedFile;
    QMainWindow& window() { return window_; }

    void shortcut(const QKeySequence& sequence) {
        for (QAction* action : menu_.actions()) {
            if (action->shortcut() == sequence) {
                action->trigger();
                return;
            }
        }
        QFAIL("Missing shortcut");
    }

    je::CodeEditor* editor() { return editor_; }

    void trigger(const QString& text, int occurrence = 0) {
        int skip = occurrence;
        QAction* action = find(menu_.actions(), text, skip);
        QVERIFY2(action != nullptr, qPrintable(text));
        action->trigger();
    }

    void place(int position) {
        QTextCursor cursor = editor_->textCursor();
        cursor.setPosition(position);
        editor_->setTextCursor(cursor);
    }

private:
    static QAction* find(const QList<QAction*>& actions, const QString& text, int& skip) {
        for (QAction* action : actions) {
            if (QMenu* menu = action->menu()) {
                if (QAction* found = find(menu->actions(), text, skip)) {
                    return found;
                }
            } else if (action->text().section(u'\t', 0, 0) == text && skip-- == 0) {
                return action;
            }
        }
        return nullptr;
    }

    QMainWindow window_;
    QMenu menu_;
    je::CodeEditor* editor_;
    je::BreakpointStore* bookmarks_;
    je::NavigationActions* actions_ = nullptr;
};

}  // namespace

class TestNavigationActions : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        // 書籤會寫入設定檔：測試用自己的資料夾，絕不碰使用者的設定
        // Bookmarks write the settings: the test uses its own folder and never touches the user's.
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void switchBetweenHeadersAndSources() {
        Fixture fixture;
        QTemporaryDir project;
        const QString source = project.filePath("audio.v2.cpp");
        const QString header = project.filePath("audio.v2.hpp");
        QVERIFY(QFile(source).open(QIODevice::WriteOnly));
        QVERIFY(QFile(header).open(QIODevice::WriteOnly));
        fixture.editor()->setFilePath(source);
        fixture.shortcut(QKeySequence(Qt::Key_F10));
        QCOMPARE(fixture.openedFile, header);
        fixture.editor()->setFilePath(header);
        fixture.shortcut(QKeySequence(Qt::Key_F10));
        QCOMPARE(fixture.openedFile, source);
    }

    void toggleRenderedMarkdownRestoresSplit() {
        Fixture fixture;
        fixture.window().takeCentralWidget();
        auto* pane = new je::MarkdownPane(fixture.editor());
        fixture.window().setCentralWidget(pane);
        pane->setViewLayout(je::MarkdownPane::ViewLayout::Split);
        fixture.shortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Q));
        QCOMPARE(pane->viewLayout(), je::MarkdownPane::ViewLayout::PreviewOnly);
        fixture.shortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Q));
        QCOMPARE(pane->viewLayout(), je::MarkdownPane::ViewLayout::Split);
    }

    void showHiddenMainMenu() {
        Fixture fixture;
        QMenuBar* bar = fixture.window().menuBar();
        bar->addMenu("File");
        bar->hide();
        fixture.shortcut(QKeySequence(Qt::ALT | Qt::Key_Backslash));
        QVERIFY(!bar->isHidden());
    }

    void statementsMoveAsWholes() {
        Fixture fixture;
        fixture.editor()->setLanguage("python");
        fixture.editor()->setPlainText("def f():\n    a = 1\n    if a:\n        b = 2\n    return a\n");
        fixture.place(fixture.editor()->document()->findBlockByNumber(1).position() + 4);
        fixture.trigger("Move Statement Down");
        QCOMPARE(fixture.editor()->toPlainText(), QString("def f():\n    if a:\n        b = 2\n    a = 1\n    return a\n"));
        QCOMPARE(fixture.editor()->textCursor().blockNumber(), 3);
    }

    void elementsSwapInsideTheCall() {
        Fixture fixture;
        fixture.editor()->setLanguage("python");
        fixture.editor()->setPlainText("f(alpha, beta)\n");
        fixture.place(3);
        fixture.trigger("Move Element Right");
        QCOMPARE(fixture.editor()->toPlainText(), QString("f(beta, alpha)\n"));
        QCOMPARE(fixture.editor()->textCursor().position(), 9);
    }

    void wordsExpandAndCycle() {
        Fixture fixture;
        fixture.editor()->setPlainText("value valley\nva");
        fixture.place(static_cast<int>(fixture.editor()->toPlainText().size()));
        fixture.trigger("Cyclic Expand Word");
        QVERIFY(fixture.editor()->toPlainText().endsWith("\nvalley"));
        fixture.trigger("Cyclic Expand Word");
        QVERIFY(fixture.editor()->toPlainText().endsWith("\nvalue"));
    }

    void editorKeysSplitJumpAndOverwrite() {
        Fixture fixture;
        fixture.editor()->setPlainText("    call(x)");
        fixture.place(9);
        QTest::keyClick(fixture.editor(), Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(fixture.editor()->toPlainText(), QString("    call(\n    x)"));
        QCOMPARE(fixture.editor()->textCursor().position(), 9);
        fixture.place(static_cast<int>(fixture.editor()->toPlainText().size()) - 1);
        QTest::keyClick(fixture.editor(), Qt::Key_Tab);
        QCOMPARE(fixture.editor()->textCursor().position(), static_cast<int>(fixture.editor()->toPlainText().size()));
        QTest::keyClick(fixture.editor(), Qt::Key_Insert);
        QVERIFY(fixture.editor()->overwriteMode());
    }

    void bracesBlocksAndAutoIndent() {
        Fixture fixture;
        fixture.editor()->setPlainText("x = f(a, [b])\n");
        fixture.place(5);
        fixture.trigger("Move Caret to Matching Brace");
        QCOMPARE(fixture.editor()->textCursor().position(), 12);
        fixture.place(7);
        fixture.trigger("Move Caret to Code Block End");
        QCOMPARE(fixture.editor()->textCursor().position(), 12);
        fixture.editor()->setLanguage("python");
        fixture.editor()->setPlainText("def f():\nx = 1\n");
        fixture.place(10);
        fixture.trigger("Auto-Indent Lines");
        QCOMPARE(fixture.editor()->toPlainText(), QString("def f():\n    x = 1\n"));
    }

    void selectionFoldsAndNumberedBookmarksWork() {
        Fixture fixture;
        QTemporaryDir dir;
        QFile file(dir.filePath("marks.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("a\nb\nc\nd\n");
        file.close();
        QVERIFY(fixture.editor()->loadFile(file.fileName(), nullptr));
        QTextCursor cursor = fixture.editor()->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(5, QTextCursor::KeepAnchor);
        fixture.editor()->setTextCursor(cursor);
        fixture.trigger("Fold Selection");
        QVERIFY(fixture.editor()->folding()->isFolded(0));
        QVERIFY(!fixture.editor()->document()->findBlockByNumber(1).isVisible());
        fixture.editor()->folding()->unfoldAll();
        fixture.place(6);
        // 第一個 "Bookmark 3" 是 Toggle，第二個是 Go to / The first "Bookmark 3" toggles, the second goes to it.
        fixture.trigger("Bookmark 3", 0);
        fixture.place(0);
        fixture.trigger("Bookmark 3", 1);
        QCOMPARE(fixture.editor()->textCursor().blockNumber(), 3);
    }

    void caretsGoToLineEnds() {
        Fixture fixture;
        fixture.editor()->setPlainText("one\ntwo\nthree");
        QTextCursor cursor = fixture.editor()->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(9, QTextCursor::KeepAnchor);
        fixture.editor()->setTextCursor(cursor);
        fixture.trigger("Add Carets to Ends of Selected Lines");
        QCOMPARE(fixture.editor()->multiCursor()->extraCursors().size(), 2);
        QCOMPARE(fixture.editor()->textCursor().position(), 13);
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestNavigationActions)
#include "test_navigation_actions.moc"
