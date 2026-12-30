#include "core/BackgroundTasks.h"
#include "core/BreakpointStore.h"
#include "ui/BookmarksPanel.h"
#include "ui/CodeEditor.h"
#include "ui/FoldingController.h"
#include "ui/HierarchyPanel.h"
#include "ui/MainWindow.h"
#include "ui/MarkdownPane.h"
#include "ui/MultiCursor.h"
#include "ui/NavigationActions.h"
#include "ui/QuickOpenDialog.h"
#include "ui/RunAnythingPopup.h"

#include <QAction>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QShortcut>
#include <QFile>
#include <QTemporaryDir>
#include <QTabBar>
#include <QTextBlock>
#include <QTreeView>
#include <QTreeWidget>
#include <QToolButton>
#include <QAbstractItemModelTester>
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

    void modifierTaps_data() {
        QTest::addColumn<Qt::Key>("key");
        QTest::addColumn<Qt::KeyboardModifier>("modifier");
        QTest::newRow("search") << Qt::Key_Shift << Qt::ShiftModifier;
        QTest::newRow("run") << Qt::Key_Control << Qt::ControlModifier;
    }

    void modifierTaps() {
        QFETCH(Qt::Key, key);
        QFETCH(Qt::KeyboardModifier, modifier);
        je::MainWindow window;
        QToolButton target(&window);
        window.show();
        window.activateWindow();
        target.setFocus();
        QTRY_COMPARE(QApplication::activeWindow(), &window);
        const auto popups = [&] {
            return window.findChildren<je::QuickOpenDialog*>().size() + window.findChildren<je::RunAnythingPopup*>().size();
        };
        QShortcut shortcut(QKeySequence(QKeyCombination(modifier, Qt::Key_F22)), &window);
        QSignalSpy activated(&shortcut, &QShortcut::activated);
        QTest::keyClick(&target, Qt::Key_F22, modifier);
        QTest::keyClick(&target, Qt::Key_F22, modifier);
        QCoreApplication::processEvents();
        QCOMPARE(activated.count(), 2);
        QCOMPARE(popups(), 0);
        QTest::keyClick(&target, key);
        QCoreApplication::processEvents();
        QCOMPARE(popups(), 0);
        QTest::keyClick(&target, Qt::Key_F22, modifier);
        QTest::keyClick(&target, key);
        QCoreApplication::processEvents();
        QCOMPARE(popups(), 0);
        QTest::keyClick(&target, key);
        QTRY_COMPARE(popups(), 1);
        QCOMPARE(window.findChild<je::QuickOpenDialog*>() != nullptr, key == Qt::Key_Shift);
        QCOMPARE(window.findChild<je::RunAnythingPopup*>() != nullptr, key == Qt::Key_Control);
    }

    void bookmarkLineReadsYieldToTheEventLoopAndDiscardStaleRows() {
        QTemporaryDir dir;
        je::BreakpointStore points;
        const auto path = dir.filePath("one.txt");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("top\n");
        file.write(QByteArray(25000, 'x'));
        file.write("\nbottom\n");
        file.close();
        points.setLines(path, {0, 1});
        je::BookmarksPanel panel;
        auto* tree = panel.findChild<QTreeView*>();
        QVERIFY(tree);
        QAbstractItemModelTester tester(tree->model(), QAbstractItemModelTester::FailureReportingMode::QtTest);
        panel.refresh(&points, {});
        QCOMPARE(tree->model()->rowCount(), 0);
        panel.refresh(nullptr, {});
        points.setLines(path, {1, 2});
        panel.refresh(&points, {{u'A', {path, 2, 0}}});
        QTRY_COMPARE(tree->model()->rowCount(), 1);
        const auto fileIndex = tree->model()->index(0, 0);
        QCOMPARE(fileIndex.data().toString(), QString("one.txt"));
        QCOMPARE(tree->model()->rowCount(fileIndex), 2);
        QVERIFY(tree->model()->index(0, 0, fileIndex).data().toString().size() < 300);
        const auto row = tree->model()->index(1, 0, fileIndex);
        QCOMPARE(row.data().toString(), QString("[A] bottom"));
        QSignalSpy opened(&panel, &je::BookmarksPanel::locationActivated);
        emit tree->activated(row);
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.first().at(0).toString(), path);
        QCOMPARE(opened.first().at(1).toInt(), 2);
        panel.refresh(&points, {}, {{je::pathKey(path), "open\nnew text\nthird"}});
        QTRY_COMPARE(tree->model()->rowCount(), 1);
        QCOMPARE(tree->model()->index(0, 0, tree->model()->index(0, 0)).data().toString(), QString("new text"));
    }

    void navigationBarWalksFoldersWithoutLeavingThePopupAndSkipsBuildOutput() {
        Fixture fixture;
        QTemporaryDir dir;
        QDir root(dir.path());
        QVERIFY(root.mkpath("pkg/next"));
        QVERIFY(root.mkpath("pkg/.git"));
        QFile file(dir.filePath("pkg/next/target.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("answer = 42\n");
        file.close();
        fixture.editor()->setFilePath(dir.filePath("pkg/active.py"));
        fixture.editor()->setPlainText("def unsaved():\n    return 0\n");
        fixture.shortcut(QKeySequence("Alt+Home"));
        auto* chooser = fixture.window().findChild<je::QuickOpenDialog*>();
        QVERIFY(chooser);
        auto* tabs = chooser->findChild<QTabBar*>();
        auto* entries = chooser->findChild<QListWidget*>();
        auto* filter = chooser->findChild<QLineEdit*>();
        QVERIFY(tabs && filter && entries);
        QCOMPARE(tabs->tabText(tabs->currentIndex()), QString("pkg"));
        QTRY_COMPARE(entries->count(), 2);
        QCOMPARE(entries->item(0)->text(), QString("next"));
        QTest::keyClick(filter, Qt::Key_Right);
        QCOMPARE(tabs->tabText(tabs->currentIndex()), QString("active.py"));
        QTRY_COMPARE(entries->count(), 1);
        QVERIFY(entries->item(0)->text().contains("unsaved"));
        QTest::keyClick(filter, Qt::Key_Left);
        QTRY_COMPARE(entries->count(), 2);
        QTest::keyClick(filter, Qt::Key_Return);
        QTRY_COMPARE(tabs->tabText(tabs->currentIndex()), QString("next"));
        QTRY_COMPARE(entries->count(), 1);
        QCOMPARE(entries->item(0)->text(), QString("target.py"));
        QTest::keyClick(filter, Qt::Key_Backspace);
        QTRY_COMPARE(tabs->tabText(tabs->currentIndex()), QString("pkg"));
        QTRY_COMPARE(entries->count(), 2);
        QTest::keyClick(filter, Qt::Key_Return);
        QTRY_COMPARE(entries->count(), 1);
        QTest::keyClick(filter, Qt::Key_Return);
        QTRY_COMPARE(fixture.openedFile, file.fileName());
    }

    void methodsNavigateBothDirectionsAndRelatedSymbolsUseUnsavedText() {
        Fixture fixture;
        QTemporaryDir dir;
        auto* editor = fixture.editor();
        editor->setFilePath(dir.filePath("unsaved.py"));
        editor->setPlainText("class Parent:\n    def run(self): pass\nclass Middle(Parent):\n"
                             "    def run(self): pass\nclass Leaf(Middle):\n    def run(self): pass\n");
        editor->goTo({3, 8});
        auto* panel = fixture.window().findChild<je::HierarchyPanel*>();
        auto* tree = panel->findChild<QTreeWidget*>();
        fixture.shortcut(QKeySequence("Ctrl+Shift+H"));
        QTRY_COMPARE(tree->topLevelItemCount(), 1);
        auto* root = tree->topLevelItem(0);
        QVERIFY(root->text(0).contains("Middle.run"));
        QCOMPARE(root->childCount(), 1);
        QVERIFY(root->child(0)->text(0).contains("Parent.run"));
        panel->findChild<QToolButton*>()->click();
        root = tree->topLevelItem(0);
        QCOMPARE(root->childCount(), 1);
        QVERIFY(root->child(0)->text(0).contains("Leaf.run"));
        fixture.shortcut(QKeySequence("Ctrl+Alt+Home"));
        QTRY_VERIFY(fixture.window().findChild<je::QuickOpenDialog*>());
        auto* popup = fixture.window().findChild<je::QuickOpenDialog*>();
        auto* list = popup->findChild<QListWidget*>();
        QTRY_COMPARE(list->count(), 2);
        popup->reject();
        fixture.shortcut(QKeySequence("Ctrl+U"));
        QTRY_COMPARE(editor->textCursor().blockNumber(), 1);
    }

    void cancelledOrStaleMethodSearchDoesNotDisplaceTheCurrentEditor() {
        Fixture fixture;
        QTemporaryDir dir;
        auto* editor = fixture.editor();
        editor->setFilePath(dir.filePath("unsaved.py"));
        editor->setPlainText("class Base:\n    def run(self): pass\nclass Child(Base):\n    def run(self): pass\n");
        auto& tasks = je::BackgroundTasks::instance();
        QTRY_VERIFY(tasks.active().isEmpty());
        editor->goTo({3, 8});
        fixture.shortcut(QKeySequence("Ctrl+U"));
        QCOMPARE(tasks.active().size(), 1);
        tasks.cancel(tasks.active().first().id);
        QTRY_VERIFY(tasks.active().isEmpty());
        QCOMPARE(editor->textCursor().blockNumber(), 3);
        fixture.shortcut(QKeySequence("Ctrl+U"));
        editor->goTo({2, 0});
        QTRY_VERIFY(tasks.active().isEmpty());
        QCOMPARE(editor->textCursor().blockNumber(), 2);
        fixture.shortcut(QKeySequence("Ctrl+Shift+H"));
        editor->insertPlainText("# ");
        QTRY_VERIFY(tasks.active().isEmpty());
        auto* panel = fixture.window().findChild<je::HierarchyPanel*>();
        QCOMPARE(panel->findChild<QTreeWidget*>()->topLevelItemCount(), 0);
    }

    void aSelectionDuringSearchNeverOpensAStaleRow() {
        auto dialog = std::make_unique<je::QuickOpenDialog>(nullptr, "Choose");
        dialog->setAttribute(Qt::WA_DeleteOnClose, false);
        dialog->setItems({{"first", "first.py", 1}, {"second", "second.py", 2}});
        QSignalSpy chosen(dialog.get(), &je::QuickOpenDialog::chosen);
        auto* list = dialog->findChild<QListWidget*>();
        dialog->findChild<QLineEdit*>()->setText("second");
        emit list->itemActivated(list->item(0));
        QVERIFY(chosen.isEmpty() || chosen.first().first().toInt() == 2);
    }

    void largeListsRankOnWorkersAndOnlyBuildVisibleRows() {
        je::QuickOpenDialog dialog(nullptr, "Choose");
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        const auto guiKeys = std::make_shared<std::atomic_int>(0);
        int guiRows = 0;
        dialog.setSource({200000, true,
                          [guiKeys](int i, bool) {
                              if (QThread::currentThread() == qApp->thread()) {
                                  ++*guiKeys;
                              }
                              return QString::number(i);
                          },
                          [&](int i) {
                              if (QThread::currentThread() == qApp->thread()) {
                                  ++guiRows;
                              }
                              return je::QuickItem{QString::number(i), {}, i};
                          }});
        QTRY_COMPARE(guiRows, je::QuickOpenDialog::kVisibleLimit);
        QCOMPARE(guiKeys->load(), 0);
        dialog.findChild<QLineEdit*>()->setText("199999");
        auto* list = dialog.findChild<QListWidget*>();
        QTRY_COMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), QString("199999"));
        QCOMPARE(guiRows, je::QuickOpenDialog::kVisibleLimit + 1);
        QCOMPARE(guiKeys->load(), 0);
    }

    void lateResultsCannotReplaceANewerQueryWithTheSameText() {
        je::QuickOpenDialog dialog(nullptr, "Choose");
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.setItems({{"alpha local", "", 1}});
        auto* field = dialog.findChild<QLineEdit*>();
        auto* list = dialog.findChild<QListWidget*>();
        QSignalSpy queries(&dialog, &je::QuickOpenDialog::queryChanged);
        field->setText("alpha");
        QTRY_COMPARE(queries.size(), 1);
        const auto first = dialog.queryRevision();
        dialog.setQuerySource(first, je::QuickSource::fromItems({{"alpha remote", "", 2}}));
        QCOMPARE(list->item(0)->text(), QString("alpha remote"));
        field->setText("beta");
        field->setText("alpha");
        dialog.setQuerySource(first, je::QuickSource::fromItems({{"alpha stale", "", 3}}));
        QTRY_COMPARE(queries.size(), 2);
        QCOMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->text(), QString("alpha local"));
    }

    void enteringANewQuerySupersedesPendingRanking() {
        auto dialog = std::make_unique<je::QuickOpenDialog>(nullptr, "Choose");
        dialog->setAttribute(Qt::WA_DeleteOnClose, false);
        QList<je::QuickItem> rows;
        for (int i = 0; i < 12000; ++i) {
            rows.append({QString("mod%1").arg(i), QString("src/mod%1.py").arg(i), i, true});
        }
        dialog->setItems(rows);
        QSignalSpy chosen(dialog.get(), &je::QuickOpenDialog::chosenAlternate);
        auto* field = dialog->findChild<QLineEdit*>();
        field->setText("mod11111");
        field->setText("src/mod11999.py:12");
        QTest::keyClick(field, Qt::Key_Return, Qt::ShiftModifier);
        QTRY_COMPARE(chosen.size(), 1);
        QCOMPARE(chosen.first().first().toInt(), 11999);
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
