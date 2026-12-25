#include "ui/NavigationActions.h"

#include "core/BreakpointStore.h"
#include "core/FileIndex.h"
#include "core/Settings.h"
#include "syntax/DocumentMirror.h"
#include "syntax/SyntaxNavigation.h"
#include "ui/BookmarksPanel.h"
#include "ui/CodeEditor.h"
#include "ui/EditorKeyActions.h"
#include "ui/EditorLsp.h"
#include "ui/FoldingController.h"
#include "ui/HierarchyPanel.h"
#include "ui/MainMenuBar.h"
#include "ui/MarkdownPane.h"
#include "ui/MultiCursor.h"
#include "ui/ToolDock.h"
#include "ui/UsagePanel.h"

#include <QApplication>
#include <QClipboard>
#include <QDockWidget>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QTimer>

namespace je {

namespace {

constexpr int kDoubleShiftMs = 400;
constexpr int kBookmarkCount = 10;
constexpr char kMnemonicsKey[] = "mnemonicBookmarks";
constexpr int kMaxFoldLevel = 5;
constexpr int kBookmarkDelayMs = 180;

Qt::Key digitKey(int number) {
    return static_cast<Qt::Key>(Qt::Key_0 + number);
}

}  // namespace

NavigationActions::NavigationActions(QMainWindow* window, Hooks hooks)
    : QObject(window), window_(window), hooks_(std::move(hooks)), symbols_(new SymbolIndex(this)), shiftTimer_(new QTimer(this)) {
    if (hooks_.fileIndex && hooks_.fileIndex()) {
        connect(hooks_.fileIndex(), &FileIndex::rebuilding, symbols_, &SymbolIndex::markStale);
        connect(hooks_.fileIndex(), &FileIndex::externalChanges, symbols_, &SymbolIndex::markStale);
        connect(hooks_.fileIndex(), &FileIndex::projectChanged, this, &NavigationActions::cancelRelations);
    }
    shiftTimer_->setSingleShot(true);
    shiftTimer_->setInterval(kDoubleShiftMs);
    connect(shiftTimer_, &QTimer::timeout, this, [this] { shiftArmed_ = false; });
    // 連按兩下 Shift 開 Search Everywhere：只看 Shift 的按下與放開，其他事件直接放行
    // Double Shift opens Search Everywhere: only Shift presses and releases are looked at.
    qApp->installEventFilter(this);

    hierarchy_ = new HierarchyPanel(window_);
    // 第一次使用才加進工具視窗；在那之前藏起來，否則會跟著視窗顯示在左上角
    // It joins the tool windows on first use. Hidden until then, or it would show in the window's corner.
    hierarchy_->hide();
    connect(hierarchy_, &HierarchyPanel::locationActivated, this,
            [this](const QString& path, int line, int column) { hooks_.openLocation(path, {line, column}); });
    bookmarksPanel_ = new BookmarksPanel(window_);
    bookmarksDock_ = new ToolDock(tr("Bookmarks"), window_);
    bookmarksDock_->setObjectName("BookmarksDock");
    bookmarksDock_->setWidget(bookmarksPanel_);
    window_->addDockWidget(Qt::LeftDockWidgetArea, bookmarksDock_);
    bookmarksDock_->hide();
    connect(bookmarksPanel_, &BookmarksPanel::locationActivated, this,
            [this](const QString& path, int line) { hooks_.openLocation(path, {line, 0}); });
}

NavigationActions::~NavigationActions() {
    cancelRelations();
    qApp->removeEventFilter(this);
}

QAction* NavigationActions::add(QMenu* menu, const QString& text, const QKeySequence& shortcut, const std::function<void()>& slot) {
    QAction* action = menu->addAction(text);
    action->setShortcut(shortcut);
    connect(action, &QAction::triggered, this, slot);
    return action;
}

std::function<void()> NavigationActions::onEditor(const std::function<void(CodeEditor*)>& action) {
    return [this, action] {
        if (CodeEditor* editor = hooks_.currentEditor()) {
            action(editor);
        }
    };
}

EditorLsp* NavigationActions::currentLsp() const {
    CodeEditor* editor = hooks_.currentEditor();
    return editor != nullptr ? hooks_.lspFor(editor) : nullptr;
}

NavigationPoint NavigationActions::placeOf(CodeEditor* editor) const {
    const QTextCursor cursor = editor->textCursor();
    return {editor->filePath(), cursor.blockNumber(), cursor.positionInBlock()};
}

void NavigationActions::addNavigateMenuActions(QMenu* navigate) {
    navigate->addSeparator();
    add(navigate, tr("Search Everywhere\tDouble Shift"), {}, [this] { searchEverywhere(); });
    add(navigate, tr("Switch Header/Source"), QKeySequence(Qt::Key_F10), [this] { switchHeaderSource(); });
    add(navigate, tr("Go to Class…"), QKeySequence(Qt::CTRL | Qt::Key_N), [this] { goToSymbol(true); });
    add(navigate, tr("Go to Symbol…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_N), [this] { goToSymbol(false); });
    add(navigate, tr("Go to Implementation(s)"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_B), [this] {
        goToLocations("textDocument/implementation", "implementationProvider", tr("No implementation found"));
    });
    add(navigate, tr("Go to Type Declaration"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B), [this] {
        goToLocations("textDocument/typeDefinition", "typeDefinitionProvider", tr("No type declaration found"));
    });
    add(navigate, tr("Go to Super Method"), QKeySequence(Qt::CTRL | Qt::Key_U), [this] { showRelations(RelationView::Base); });
    add(navigate, tr("Related Symbol..."), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Home),
        [this] { showRelations(RelationView::Related); });
    // Ctrl+Shift+T 在終端機裡是新分頁，所以這個快捷鍵由編輯器自己處理 / Ctrl+Shift+T is a new terminal tab
    // there, so the editor handles this key itself.
    add(navigate, tr("Go to Test\tCtrl+Shift+T"), {}, [this] { goToTest(); });
    add(navigate, tr("Call Hierarchy"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_H), [this] { showHierarchy(true); });
    add(navigate, tr("Type Hierarchy"), QKeySequence(Qt::CTRL | Qt::Key_H), [this] { showHierarchy(false); });
    add(navigate, tr("Method Hierarchy"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H),
        [this] { showRelations(RelationView::Methods); });
    navigate->addSeparator();
    add(navigate, tr("Next Method"), QKeySequence(Qt::ALT | Qt::Key_Down), [this] { stepMethod(1); });
    add(navigate, tr("Previous Method"), QKeySequence(Qt::ALT | Qt::Key_Up), [this] { stepMethod(-1); });
    add(navigate, tr("Next Highlighted Error"), QKeySequence(Qt::Key_F2), [this] { stepDiagnostic(true); });
    add(navigate, tr("Previous Highlighted Error"), QKeySequence(Qt::SHIFT | Qt::Key_F2), [this] { stepDiagnostic(false); });
    add(navigate, tr("Last Edit Location"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Backspace), [this] { goToLastEdit(); });
    add(navigate, tr("Recent Locations…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E), [this] { showRecentLocations(false); });
    add(navigate, tr("Switcher"), QKeySequence(Qt::CTRL | Qt::Key_Tab), [this] { showSwitcher(false); });
    add(navigate, tr("Switcher Backward"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Backtab), [this] { showSwitcher(true); });
    add(navigate, tr("Show List of Tabs…"), {}, [this] { showTabList(); });
    add(navigate, tr("Navigation Bar"), QKeySequence(Qt::ALT | Qt::Key_Home), [this] { showNavigationBar(); });
    add(navigate, tr("File Path…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F12), [this] { showFilePath(); });
    navigate->addSeparator();
    add(navigate, tr("Show Usages…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F7), [this] { showUsagesPopup(); });
    add(navigate, tr("Find Usages in File"), QKeySequence(Qt::CTRL | Qt::Key_F7), [this] { highlightUsagesInFile(false); });
    add(navigate, tr("Highlight Usages in File"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F7), [this] { highlightUsagesInFile(true); });
    QMenu* bookmarks = navigate->addMenu(tr("Bookmarks"));
    add(bookmarks, tr("Toggle Bookmark with Mnemonic…"), QKeySequence(Qt::CTRL | Qt::Key_F11), [this] { toggleMnemonicBookmark(); });
    add(bookmarks, tr("Go to Mnemonic…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F11), [this] { goToMnemonic(); });
    QMenu* toggles = bookmarks->addMenu(tr("Toggle Numbered Bookmark"));
    QMenu* jumps = bookmarks->addMenu(tr("Go to Numbered Bookmark"));
    for (int number = 0; number < kBookmarkCount; ++number) {
        add(toggles, tr("Bookmark %1").arg(number), QKeySequence(Qt::CTRL | Qt::SHIFT | digitKey(number)),
            [this, number] { toggleNumberedBookmark(number); });
        add(jumps, tr("Bookmark %1").arg(number), QKeySequence(Qt::CTRL | digitKey(number)),
            [this, number] { goToNumberedBookmark(number); });
    }
}

void NavigationActions::addEditMenuActions(QMenu* edit) {
    edit->addSeparator();
    QMenu* caret = edit->addMenu(tr("Caret and Selection"));
    add(caret, tr("Move Caret to Matching Brace"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M), [this] { matchBrace(); });
    add(caret, tr("Move Caret to Code Block Start"), QKeySequence(Qt::CTRL | Qt::Key_BracketLeft), [this] { codeBlockEdge(false, false); });
    add(caret, tr("Move Caret to Code Block End"), QKeySequence(Qt::CTRL | Qt::Key_BracketRight), [this] { codeBlockEdge(true, false); });
    add(caret, tr("Code Block Start with Selection"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_BracketLeft),
        [this] { codeBlockEdge(false, true); })
        ->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_BracketLeft), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_BraceLeft)});
    add(caret, tr("Code Block End with Selection"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_BracketRight),
        [this] { codeBlockEdge(true, true); })
        ->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_BracketRight), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_BraceRight)});
    add(caret, tr("Add Carets to Ends of Selected Lines"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_G), [this] { addCaretsToLineEnds(); });
    QAction* column = add(caret, tr("Column Selection Mode"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Insert), [] {});
    column->setCheckable(true);
    connect(column, &QAction::toggled, this, [](bool on) { EditorKeyActions::setColumnMode(on); });
    caret->addAction(tr("Scroll to Center\tCtrl+M"))->setEnabled(false);
    caret->addAction(tr("Scroll Up / Down\tCtrl+Up / Ctrl+Down"))->setEnabled(false);
    caret->addAction(tr("Toggle Insert/Overwrite\tInsert"))->setEnabled(false);
    caret->addAction(tr("Split Line\tCtrl+Enter"))->setEnabled(false);
    caret->addAction(tr("Jump Outside Closing Bracket/Quote\tTab"))->setEnabled(false);
    add(edit, tr("Cyclic Expand Word"), QKeySequence(Qt::ALT | Qt::Key_Slash), [this] { cyclicExpandWord(false); });
    add(edit, tr("Cyclic Expand Word (Backward)"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Slash), [this] { cyclicExpandWord(true); })
        ->setShortcuts({QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Slash), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Question)});
    add(edit, tr("Paste as Plain Text"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_V), onEditor([](CodeEditor* editor) {
        editor->insertPlainText(QGuiApplication::clipboard()->text());
    }));
    add(edit, tr("Next Occurrence of the Word at Caret"), QKeySequence(Qt::CTRL | Qt::Key_F3), [this] { findWordAtCaret(false); });
    add(edit, tr("Previous Occurrence of the Word at Caret"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F3),
        [this] { findWordAtCaret(true); });
}

void NavigationActions::addCodeMenuActions(QMenu* code) {
    code->addSeparator();
    add(code, tr("Type Info"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P), [this] { showTypeInfo(); });
    add(code, tr("Quick Definition"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_I), [this] { showQuickDefinition(); });
    add(code, tr("Context Info"), QKeySequence(Qt::ALT | Qt::Key_Q), [this] { showContextInfo(); });
    add(code, tr("Error Description"), QKeySequence(Qt::CTRL | Qt::Key_F1), [this] { showErrorDescription(); });
    code->addSeparator();
    add(code, tr("Auto-Indent Lines"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_I), [this] { autoIndentLines(); });
    // Shift 加符號鍵在不同鍵盤上回報的鍵不同，兩種都綁 / Shifted symbol keys report differently per layout; bind both.
    add(code, tr("Comment with Block Comment"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Slash), [this] { blockComment(); })
        ->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Slash), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Question)});
    add(code, tr("Move Statement Up"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Up), [this] { moveStatement(-1); });
    add(code, tr("Move Statement Down"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Down), [this] { moveStatement(1); });
    add(code, tr("Move Element Left"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_Left), [this] { moveElement(-1); });
    add(code, tr("Move Element Right"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_Right), [this] { moveElement(1); });
    QMenu* folding = code->addMenu(tr("Folding Extras"));
    add(folding, tr("Fold Selection"), QKeySequence(Qt::CTRL | Qt::Key_Period), [this] { foldSelection(); });
    add(folding, tr("Fold Code Block"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Period), onEditor([](CodeEditor* editor) {
        editor->folding()->foldAtCaret();
    }))->setShortcuts({QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Period), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Greater)});
    add(folding, tr("Expand Recursively"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Equal), [this] { foldRecursively(false); });
    add(folding, tr("Collapse Recursively"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Minus), [this] { foldRecursively(true); });
    for (int level = 1; level <= kMaxFoldLevel; ++level) {
        add(folding, tr("Expand to Level %1").arg(level), QKeySequence(QKeyCombination(Qt::CTRL, Qt::Key_Asterisk), QKeyCombination(digitKey(level))),
            [this, level] { foldToLevel(level, false); });
    }
    for (int level = 1; level <= kMaxFoldLevel; ++level) {
        add(folding, tr("Expand All to Level %1").arg(level), QKeySequence(QKeyCombination(Qt::CTRL | Qt::SHIFT, Qt::Key_Asterisk), QKeyCombination(digitKey(level))),
            [this, level] { foldToLevel(level, true); });
    }
}

void NavigationActions::addViewMenuActions(QMenu* view) {
    QAction* toggle = bookmarksDock_->toggleViewAction();
    toggle->setShortcut(QKeySequence(Qt::ALT | Qt::Key_2));
    view->addAction(toggle);
    bookmarkTimer_ = new QTimer(this);
    bookmarkTimer_->setSingleShot(true);
    bookmarkTimer_->setInterval(kBookmarkDelayMs);
    connect(bookmarkTimer_, &QTimer::timeout, this, &NavigationActions::refreshBookmarks);
    connect(bookmarksDock_, &QDockWidget::visibilityChanged, this, &NavigationActions::refreshBookmarks);
    if (auto* store = hooks_.bookmarks ? hooks_.bookmarks() : nullptr) {
        connect(store, &BreakpointStore::changed, this, [this] {
            if (bookmarksDock_->isVisible()) {
                bookmarkTimer_->start();
            }
        });
    }
    add(view, tr("Show Main Menu"), QKeySequence(Qt::ALT | Qt::Key_Backslash), [this] {
        QMenuBar* bar = window_->menuBar();
        bar->show();
        // Qt 要為彈出選單選螢幕，等主視窗可見才開啟。
        // Qt needs the parent window's screen to position a popup.
        if (!bar->isVisible() || !window_->windowHandle()) {
            return;
        }
        if (auto* menu = qobject_cast<MainMenuBar*>(bar)) {
            menu->openFirstMenu();
            return;
        }
        bar->setFocus(Qt::ShortcutFocusReason);
        for (QAction* action : bar->actions()) {
            if (action->isVisible() && action->isEnabled() && action->menu()) {
                bar->setActiveAction(action);
                break;
            }
        }
    });
    add(view, tr("Toggle Markdown Preview"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Q), onEditor([](CodeEditor* editor) {
        if (auto* pane = qobject_cast<MarkdownPane*>(MarkdownPane::pageFor(editor))) {
            pane->togglePreview();
        }
    }));
    add(view, tr("Hierarchy"), {}, [this] { hooks_.showPanel(hierarchy_); });
    // 焦點在工具視窗時關掉那個視窗，否則關掉目前的分頁 / Close the focused tool window, or the current tab.
    add(view, tr("Close Active Tab"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F4), [this] {
        for (QWidget* widget = QApplication::focusWidget(); widget != nullptr; widget = widget->parentWidget()) {
            if (auto* dock = qobject_cast<QDockWidget*>(widget)) {
                dock->hide();
                return;
            }
        }
        if (CodeEditor* editor = hooks_.currentEditor()) {
            hooks_.closeEditor(editor);
        }
    });
}

void NavigationActions::attachEditor(CodeEditor* editor) {
    auto* keys = new EditorKeyActions(editor);
    connect(keys, &EditorKeyActions::goToTestRequested, this, &NavigationActions::goToTest);
    // 最近編輯的位置與記號書籤都跟著文字移動 / Recent edits and mnemonic bookmarks follow the text.
    connect(editor->mirror(), &DocumentMirror::changed, this, [this, editor](const DocumentChange& change) {
        recent_.record({editor->filePath(), change.newEnd.row, change.newEnd.column}, true);
        if (bookmarkTimer_ && bookmarksDock_->isVisible() && hooks_.bookmarks
            && hooks_.bookmarks() && !hooks_.bookmarks()->lines(editor->filePath()).isEmpty()) {
            bookmarkTimer_->start();
        }
        const LineEdit edit{change.start.row, change.start.column, change.oldEnd.row, change.newEnd.row,
                            change.removedText.isEmpty()};
        for (auto it = mnemonics_.begin(); it != mnemonics_.end(); ++it) {
            if (pathKey(it->path) == pathKey(editor->filePath())) {
                it->line = std::max(0, shiftLine(it->line, edit));
            }
        }
    });
    connect(editor, &CodeEditor::cursorMoved, this, [this, editor](int line, int column) {
        if (editor == hooks_.currentEditor()) {
            recent_.record({editor->filePath(), line, column}, false);
        }
    });
    editor->addGutterPainter([this, editor](QPainter& painter, int line, const QRect& cell) {
        for (auto it = mnemonics_.cbegin(); it != mnemonics_.cend(); ++it) {
            if (it->line == line && pathKey(it->path) == pathKey(editor->filePath())) {
                painter.setPen(editor->palette().color(QPalette::Text));
                painter.drawText(cell.adjusted(2, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, QString(it.key()));
            }
        }
    });
}

void NavigationActions::refreshBookmarks() {
    if (bookmarksDock_->isVisible() && hooks_.bookmarks) {
        bookmarksPanel_->refresh(hooks_.bookmarks(), mnemonics_, usageBuffers(hooks_.editors()));
    } else {
        bookmarksPanel_->refresh(nullptr, {});
    }
}

void NavigationActions::setProjectRoot(const QString& root) {
    cancelRelations();
    ++definitionRequest_;
    const std::unique_ptr<QSettings> settings = openSettings();
    mnemonics_.clear();
    for (const QString& entry : settings->value(projectKey(root, QLatin1StringView(kMnemonicsKey))).toStringList()) {
        const QStringList parts = entry.split(u'\t');
        if (parts.size() == 3 && parts[0].size() == 1) {
            mnemonics_.insert(parts[0][0], {parts[2], parts[1].toInt(), 0});
        }
    }
    symbols_->markStale();
    refreshBookmarks();
}

void NavigationActions::onPathRenamed(const QString& oldPath, const QString& newPath) {
    recent_.renamePath(oldPath, newPath);
    symbols_->markStale();
}

bool NavigationActions::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    if (type != QEvent::KeyPress && type != QEvent::KeyRelease) {
        return QObject::eventFilter(watched, event);
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() != Qt::Key_Shift) {
        // 其他按鍵打斷連按 / Any other key breaks the double press.
        if (type == QEvent::KeyPress) {
            shiftArmed_ = false;
        }
        return QObject::eventFilter(watched, event);
    }
    if (type == QEvent::KeyRelease && !key->isAutoRepeat() && key->modifiers() == Qt::NoModifier
        && QApplication::activeWindow() == window_) {
        // 同一個放開事件會先送到視窗、再沿父元件傳遞，應用程式過濾器會看到好幾次；同一時間戳只算一次。
        // One release reaches the filter several times (the window, then each parent it propagates
        // to), so a single press must not count twice: one timestamp counts once.
        if (key->timestamp() != 0 && key->timestamp() == shiftReleaseTimestamp_) {
            return QObject::eventFilter(watched, event);
        }
        shiftReleaseTimestamp_ = key->timestamp();
        if (shiftArmed_ && shiftTimer_->isActive()) {
            shiftArmed_ = false;
            QTimer::singleShot(0, this, &NavigationActions::searchEverywhere);
        } else {
            shiftArmed_ = true;
            shiftTimer_->start();
        }
    }
    return QObject::eventFilter(watched, event);
}

}  // namespace je
