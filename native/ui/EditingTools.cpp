#include "ui/EditingTools.h"

#include "core/BreakpointStore.h"
#include "core/LanguageRegistry.h"
#include "core/LspTypes.h"
#include "core/Settings.h"
#include "core/TextEncodings.h"
#include "core/TextTransforms.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/DroppedFiles.h"
#include "ui/FoldingController.h"
#include "ui/MacroRecorder.h"
#include "ui/QuickOpenDialog.h"
#include "ui/SnippetController.h"
#include "ui/TextActions.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"
#include "ui/UsageHighlighter.h"

#include <QApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QScrollBar>
#include <QStatusBar>
#include <QTextBlock>
#include <QTimer>
#include <QToolButton>

namespace je {

namespace {

constexpr char kBookmarksKey[] = "bookmarks";
constexpr int kBookmarkBarWidth = 3;
constexpr int kMillisecondsPerSecond = 1000;
constexpr int kPreviewLength = 80;

using text_actions::Scope;

// 把一個純文字轉換包成 text_actions 要的形式 / Wrap a plain transform in the form text_actions takes.
text_actions::Transform plain(QString (*transform)(const QString&)) {
    return [transform](const QString& text) { return std::optional<QString>(transform(text)); };
}

QToolButton* indicator(QWidget* parent, const QString& tip) {
    auto* button = new QToolButton(parent);
    button->setAutoRaise(true);
    button->setToolTip(tip);
    button->setPopupMode(QToolButton::InstantPopup);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    return button;
}

}  // namespace

EditingTools::EditingTools(QMainWindow* window, Hooks hooks)
    : QObject(window),
      window_(window),
      hooks_(std::move(hooks)),
      bookmarks_(new BreakpointStore(this)),
      macros_(new MacroRecorder(this)),
      idleTimer_(new QTimer(this)) {
    idleTimer_->setSingleShot(true);
    connect(idleTimer_, &QTimer::timeout, this, &EditingTools::autoSave);
    // PyCharm 預設在切到別的程式時存檔 / PyCharm saves when the user switches to another application.
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state != Qt::ApplicationActive && autoSaveOnDeactivate_) {
            autoSave();
        }
    });
    connect(macros_, &MacroRecorder::recordingChanged, this, [this](bool recording) {
        if (recordAction_ != nullptr) {
            recordAction_->setText(recording ? tr("Stop Macro Recording") : tr("Start Macro Recording"));
        }
        window_->statusBar()->showMessage(recording ? tr("Recording a macro…") : tr("Macro recorded: %n step(s)", nullptr, macros_->stepCount()));
    });
    window_->setAcceptDrops(true);
    window_->installEventFilter(this);
    applySettings();
}

EditingTools::~EditingTools() = default;

QAction* EditingTools::add(QMenu* menu, const QString& text, const QKeySequence& shortcut, const std::function<void()>& slot) {
    QAction* action = menu->addAction(text);
    action->setShortcut(shortcut);
    connect(action, &QAction::triggered, this, slot);
    return action;
}

std::function<void()> EditingTools::onEditor(const std::function<void(CodeEditor*)>& action) {
    return [this, action] {
        if (CodeEditor* editor = hooks_.currentEditor()) {
            action(editor);
        }
    };
}

void EditingTools::applySettings() {
    const std::unique_ptr<QSettings> settings = openSettings();
    autoSaveOnDeactivate_ = settings->value(QLatin1StringView(kAutoSaveOnDeactivateKey), true).toBool();
    const int idleSeconds = settings->value(QLatin1StringView(kAutoSaveIdleSecondsKey), 0).toInt();
    idleTimer_->setInterval(idleSeconds * kMillisecondsPerSecond);
    if (idleSeconds <= 0) {
        idleTimer_->stop();
    }
}

void EditingTools::autoSave() {
    // 沒有檔名的新檔不自動存：存檔對話框不該自己跳出來
    // Untitled buffers are never auto-saved: a Save As dialog must not pop up by itself.
    for (CodeEditor* editor : hooks_.editors()) {
        if (!editor->isReadOnly() && !editor->isSaving() && editor->document()->isModified() && !editor->filePath().isEmpty()) {
            hooks_.saveEditor(editor);
        }
    }
}

void EditingTools::attachEditor(CodeEditor* editor, EditorLsp* lsp) {
    snippets_.insert(editor, new SnippetController(editor));
    new UsageHighlighter(editor, lsp);
    macros_->watch(editor);
    connectBookmarks(editor);
    editor->viewport()->installEventFilter(this);
    if (!editor->isLargeFile() && editor->languageId() == QStringLiteral("markdown")) {
        editor->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    }
    connect(editor, &CodeEditor::formatChanged, this, &EditingTools::updateIndicators);
    connect(editor->document(), &QTextDocument::contentsChanged, this, [this] {
        if (idleTimer_->interval() > 0) {
            idleTimer_->start();
        }
    });
    connect(editor, &QObject::destroyed, this, [this, editor] { snippets_.remove(editor); });
}

void EditingTools::setCurrentEditor(CodeEditor* editor) {
    current_ = editor;
    updateIndicators();
}

void EditingTools::addFileMenuActions(QMenu* file) {
    QMenu* reload = file->addMenu(tr("Reload with Encoding"));
    connect(reload, &QMenu::aboutToShow, this, [this, reload] { populateEncodingMenu(reload, true); });
    QMenu* convert = file->addMenu(tr("Convert to Encoding"));
    connect(convert, &QMenu::aboutToShow, this, [this, convert] { populateEncodingMenu(convert, false); });
    QMenu* separators = file->addMenu(tr("Line Separators"));
    connect(separators, &QMenu::aboutToShow, this, [this, separators] { populateLineSeparatorMenu(separators); });
}

void EditingTools::populateEncodingMenu(QMenu* menu, bool reload) {
    menu->clear();
    CodeEditor* editor = hooks_.currentEditor();
    for (const EncodingChoice& choice : encodingChoices()) {
        QAction* action = menu->addAction(choice.label);
        action->setCheckable(true);
        action->setChecked(editor != nullptr && editor->encodingName() == choice.name);
        // 這台機器的 Qt 沒有這個編碼時變灰 / Greyed out when Qt on this machine lacks the encoding.
        action->setEnabled(editor != nullptr && isEncodingAvailable(choice.name));
        const QString name = choice.name;
        connect(action, &QAction::triggered, this, [this, name, reload] {
            CodeEditor* target = hooks_.currentEditor();
            if (target == nullptr) {
                return;
            }
            if (reload) {
                reloadWithEncoding(target, name);
            } else {
                target->convertToEncoding(name);
            }
        });
    }
}

void EditingTools::reloadWithEncoding(CodeEditor* editor, const QString& name) {
    if (editor->document()->isModified()
        && QMessageBox::question(window_, tr("Reload with Encoding"),
                                 tr("%1 has unsaved changes, which reloading discards. Continue?").arg(editor->displayName()))
               != QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!editor->reloadWithEncoding(name, &error)) {
        QMessageBox::warning(window_, tr("Reload with Encoding"), error);
    }
}

void EditingTools::populateLineSeparatorMenu(QMenu* menu) {
    menu->clear();
    CodeEditor* editor = hooks_.currentEditor();
    const QList<std::pair<QString, QString>> choices = {{QStringLiteral("LF"), tr("LF - Unix and macOS (\\n)")},
                                                        {QStringLiteral("CRLF"), tr("CRLF - Windows (\\r\\n)")},
                                                        {QStringLiteral("CR"), tr("CR - Classic Mac OS (\\r)")}};
    for (const auto& [name, label] : choices) {
        QAction* action = menu->addAction(label);
        action->setCheckable(true);
        action->setEnabled(editor != nullptr);
        action->setChecked(editor != nullptr && lineSeparatorName(editor->lineSeparator()) == name);
        connect(action, &QAction::triggered, this, [this, name] {
            if (CodeEditor* target = hooks_.currentEditor()) {
                target->setLineSeparator(lineSeparatorFromName(name));
            }
        });
    }
}

void EditingTools::addEditMenuActions(QMenu* edit) {
    edit->addSeparator();
    add(edit, tr("Extend Selection"), QKeySequence(Qt::CTRL | Qt::Key_W), onEditor(&text_actions::extendSelection));
    add(edit, tr("Shrink Selection"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_W), onEditor(&text_actions::shrinkSelection));
    add(edit, tr("Insert Live Template…"), QKeySequence(Qt::CTRL | Qt::Key_J), [this] { insertLiveTemplate(SnippetMode::Insert); });
    add(edit, tr("Surround with Live Template…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_J),
        [this] { insertLiveTemplate(SnippetMode::Surround); });
    addTextMenu(edit);
    addMacroMenu(edit);
}

void EditingTools::addTextMenu(QMenu* edit) {
    QMenu* text = edit->addMenu(tr("Text"));
    const auto transform = [this](Scope scope, const text_actions::Transform& function) {
        return onEditor([scope, function](CodeEditor* editor) { text_actions::apply(editor, scope, function); });
    };
    add(text, tr("Toggle Case"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_U), transform(Scope::SelectionOrWord, plain(&text::toggleCase)));
    add(text, tr("Join Lines"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_J), onEditor([](CodeEditor* editor) {
        // 沒有選取時把這一行和下一行接起來 / Without a selection, join this line with the next one.
        QTextCursor cursor = editor->textCursor();
        if (!cursor.hasSelection()) {
            cursor.movePosition(QTextCursor::StartOfBlock);
            cursor.movePosition(QTextCursor::Down, QTextCursor::KeepAnchor);
            cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            editor->setTextCursor(cursor);
        }
        text_actions::apply(editor, Scope::SelectionOrLine, plain(&text::joinLines));
    }));
    text->addSeparator();
    add(text, tr("Sort Lines"), {}, transform(Scope::SelectionOrDocument, [](const QString& value) {
        return std::optional<QString>(text::sortLines(value, false));
    }));
    add(text, tr("Sort Lines Naturally"), {}, transform(Scope::SelectionOrDocument, plain(&text::sortLinesNaturally)));
    add(text, tr("Reverse Lines"), {}, transform(Scope::SelectionOrDocument, plain(&text::reverseLines)));
    add(text, tr("Remove Duplicate Lines"), {}, transform(Scope::SelectionOrDocument, plain(&text::removeDuplicateLines)));
    add(text, tr("Remove Blank Lines"), {}, transform(Scope::SelectionOrDocument, plain(&text::removeBlankLines)));
    add(text, tr("Trim Trailing Whitespace"), {}, transform(Scope::SelectionOrDocument, plain(&text::trimTrailingWhitespace)));
    add(text, tr("Indentation to Spaces"), {}, transform(Scope::SelectionOrDocument, [](const QString& value) {
        return std::optional<QString>(text::indentationToSpaces(value, CodeEditor::kIndentWidth));
    }));
    add(text, tr("Indentation to Tabs"), {}, transform(Scope::SelectionOrDocument, [](const QString& value) {
        return std::optional<QString>(text::indentationToTabs(value, CodeEditor::kIndentWidth));
    }));
    add(text, tr("Align by Delimiter…"), {}, onEditor([this](CodeEditor* editor) { text_actions::alignByDelimiter(editor, window_); }));
    text->addSeparator();
    addConversionMenus(text);
    text->addSeparator();
    add(text, tr("Increment Number"), {}, onEditor([](CodeEditor* editor) { text_actions::incrementNumber(editor, 1); }));
    add(text, tr("Decrement Number"), {}, onEditor([](CodeEditor* editor) { text_actions::incrementNumber(editor, -1); }));
    add(text, tr("Statistics…"), {}, onEditor([this](CodeEditor* editor) { text_actions::showStatistics(editor, window_); }));
}

void EditingTools::addConversionMenus(QMenu* text) {
    const auto transform = [this](Scope scope, const text_actions::Transform& function) {
        return onEditor([scope, function](CodeEditor* editor) { text_actions::apply(editor, scope, function); });
    };
    QMenu* naming = text->addMenu(tr("Naming Style"));
    const QList<std::pair<QString, text::NamingStyle>> styles = {
        {QStringLiteral("snake_case"), text::NamingStyle::Snake},  {QStringLiteral("camelCase"), text::NamingStyle::Camel},
        {QStringLiteral("PascalCase"), text::NamingStyle::Pascal}, {QStringLiteral("kebab-case"), text::NamingStyle::Kebab},
        {QStringLiteral("UPPER_SNAKE_CASE"), text::NamingStyle::UpperSnake}};
    for (const auto& [label, style] : styles) {
        add(naming, label, {}, transform(Scope::SelectionOrWord, [style](const QString& value) {
            return std::optional<QString>(text::toNamingStyle(value, style));
        }));
    }
    QMenu* encode = text->addMenu(tr("Encode / Decode"));
    add(encode, tr("Base64 Encode"), {}, transform(Scope::SelectionOrLine, plain(&text::base64Encode)));
    add(encode, tr("Base64 Decode"), {}, transform(Scope::SelectionOrLine, &text::base64Decode));
    add(encode, tr("URL Encode"), {}, transform(Scope::SelectionOrLine, plain(&text::urlEncode)));
    add(encode, tr("URL Decode"), {}, transform(Scope::SelectionOrLine, plain(&text::urlDecode)));
    add(encode, tr("HTML Escape"), {}, transform(Scope::SelectionOrLine, plain(&text::htmlEscape)));
    add(encode, tr("HTML Unescape"), {}, transform(Scope::SelectionOrLine, plain(&text::htmlUnescape)));
    add(encode, tr("JSON String Escape"), {}, transform(Scope::SelectionOrLine, plain(&text::jsonEscape)));
    add(encode, tr("JSON String Unescape"), {}, transform(Scope::SelectionOrLine, &text::jsonUnescape));
    QMenu* bases = text->addMenu(tr("Number Base"));
    for (const auto& [label, base] : QList<std::pair<QString, int>>{{tr("To Hexadecimal"), 16}, {tr("To Decimal"), 10}, {tr("To Binary"), 2}}) {
        add(bases, label, {}, transform(Scope::SelectionOrWord, [base](const QString& value) { return text::convertNumberBase(value, base); }));
    }
}

void EditingTools::addMacroMenu(QMenu* edit) {
    QMenu* macros = edit->addMenu(tr("Macros"));
    recordAction_ = add(macros, tr("Start Macro Recording"), {}, [this] {
        if (macros_->isRecording()) {
            macros_->stop();
        } else {
            macros_->start(hooks_.editors());
        }
    });
    add(macros, tr("Play Back Last Macro"), {}, [this] {
        if (macros_->isRecording()) {
            macros_->stop();
        }
        macros_->play(hooks_.currentEditor());
    });
}

void EditingTools::insertLiveTemplate(SnippetMode mode) {
    const QPointer<CodeEditor> editor = hooks_.currentEditor();
    const QPointer<SnippetController> target = snippets_.value(editor);
    if (!target || !editor || editor->isReadOnly()) {
        return;
    }
    constexpr int kMessageMs = 4000;
    const bool surround = mode == SnippetMode::Surround;
    const auto cursor = editor->textCursor();
    if (surround && !cursor.hasSelection()) {
        window_->statusBar()->showMessage(tr("Select the text to surround first."), kMessageMs);
        return;
    }
    if (surround && cursor.selectionEnd() - cursor.selectionStart() > kMaxSnippetSelection) {
        window_->statusBar()->showMessage(tr("Select at most %1 characters for a live template.").arg(kMaxSnippetSelection), kMessageMs);
        return;
    }
    const auto language = editor->languageId();
    auto* dialog = new QuickOpenDialog(window_, surround ? tr("Surround with Live Template…") : tr("Insert live template"));
    const auto refresh = [dialog, mode, language] {
        const auto options = SnippetLibrary::instance().forLanguage(language, mode);
        dialog->setSource({static_cast<int>(options.size()), false,
                           [options](int row, bool) { return options.at(row).trigger; },
                           [options](int row) {
                               const auto& item = options.at(row);
                               return QuickItem{item.trigger, item.description, item.trigger};
                           }});
    };
    connect(&SnippetLibrary::instance(), &SnippetLibrary::changed, dialog, refresh);
    connect(&SnippetLibrary::instance(), &SnippetLibrary::invalidated, dialog, &QDialog::reject);
    connect(editor, &QObject::destroyed, dialog, &QDialog::reject);
    connect(dialog, &QuickOpenDialog::chosen, this,
            [this, editor, target, language, mode, revision = editor->textRevision(), path = editor->filePath(),
             position = cursor.position(), anchor = cursor.anchor()](const QVariant& value) {
        if (!editor || !target || editor != hooks_.currentEditor() || !editor->isVisible() || editor->isReadOnly()
            || editor->textRevision() != revision || editor->filePath() != path || editor->languageId() != language
            || editor->textCursor().position() != position || editor->textCursor().anchor() != anchor) {
            return;
        }
        const auto item = SnippetLibrary::instance().find(language, value.toString(), mode);
        if (item && !(mode == SnippetMode::Insert ? target->insert(*item) : target->surround(*item))) {
            window_->statusBar()->showMessage(tr("Cannot expand this template at the current selection."), kMessageMs);
        }
    });
    refresh();
    dialog->popup();
}

void EditingTools::addNavigateMenuActions(QMenu* navigate) {
    navigate->addSeparator();
    // PyCharm：F11 切換書籤、Shift+F11 顯示所有書籤；上一個／下一個沒有預設快捷鍵（Ctrl+Alt+L 是排版）
    // PyCharm: F11 toggles a bookmark and Shift+F11 lists them; previous/next have no default keys
    // (Ctrl+Alt+L is Reformat Code).
    add(navigate, tr("Toggle Bookmark"), QKeySequence(Qt::Key_F11), [this] { toggleBookmark(); });
    add(navigate, tr("Show Bookmarks…"), QKeySequence(Qt::SHIFT | Qt::Key_F11), [this] { showBookmarks(); });
    add(navigate, tr("Next Bookmark"), {}, [this] { jumpToBookmark(1); });
    add(navigate, tr("Previous Bookmark"), {}, [this] { jumpToBookmark(-1); });
}

void EditingTools::connectBookmarks(CodeEditor* editor) {
    editor->addGutterPainter([this, editor](QPainter& painter, int line, const QRect& cell) {
        if (bookmarks_->contains(editor->filePath(), line)) {
            painter.fillRect(QRect(cell.left(), cell.top(), scaled(kBookmarkBarWidth), cell.height()), currentTheme().accent);
        }
    });
    connect(bookmarks_, &BreakpointStore::changed, editor, [editor](const QString& path) {
        if (pathKey(path) == pathKey(editor->filePath())) {
            editor->gutter()->update();
        }
    });
    // 書籤跟著文字走，和中斷點一樣 / Bookmarks stay with their text, like breakpoints.
    connect(editor->mirror(), &DocumentMirror::changed, this, [this, editor](const DocumentChange& change) {
        const QList<int> lines = bookmarks_->lines(editor->filePath());
        if (!lines.isEmpty()) {
            const LineEdit edit{change.start.row, change.start.column, change.oldEnd.row, change.newEnd.row,
                                change.removedText.isEmpty()};
            bookmarks_->setLines(editor->filePath(), shiftBreakpointLines(lines, edit));
        }
    });
}

void EditingTools::toggleBookmark() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor != nullptr && !editor->filePath().isEmpty()) {
        bookmarks_->toggle(editor->filePath(), editor->textCursor().blockNumber());
    }
}

void EditingTools::jumpToBookmark(int direction) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    const QList<int> lines = bookmarks_->lines(editor->filePath());
    const int here = editor->textCursor().blockNumber();
    int target = -1;
    for (const int line : lines) {
        if ((direction > 0 && line > here && (target < 0 || line < target)) || (direction < 0 && line < here && line > target)) {
            target = line;
        }
    }
    // 到底了就繞回另一端 / Past the end, wrap around to the other end.
    if (target < 0 && !lines.isEmpty()) {
        target = direction > 0 ? lines.first() : lines.last();
    }
    if (target >= 0) {
        editor->goTo({target, 0});
    }
}

void EditingTools::showBookmarks() {
    auto* dialog = new QuickOpenDialog(window_, tr("Bookmarks"));
    QList<QuickItem> items;
    const QDir root(hooks_.projectRoot());
    for (const QString& path : bookmarks_->paths()) {
        for (const int line : bookmarks_->lines(path)) {
            items.append({QStringLiteral("%1:%2").arg(root.relativeFilePath(path)).arg(line + 1), QString(),
                          QVariantList{path, line}});
        }
    }
    dialog->setKeepOrder(true);
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) {
        const QVariantList place = value.toList();
        hooks_.openFile(place.value(0).toString());
        if (CodeEditor* editor = hooks_.currentEditor()) {
            editor->goTo({place.value(1).toInt(), 0});
        }
    });
    dialog->popup();
}

void EditingTools::setProjectRoot(const QString& root) {
    saveProjectState();
    projectRoot_ = root;
    bookmarks_->clear();
    if (!root.isEmpty()) {
        bookmarks_->load(openSettings()->value(projectKey(root, QLatin1StringView(kBookmarksKey))).toStringList());
    }
}

void EditingTools::saveProjectState() {
    if (!projectRoot_.isEmpty()) {
        openSettings()->setValue(projectKey(projectRoot_, QLatin1StringView(kBookmarksKey)), bookmarks_->save());
    }
}

void EditingTools::addViewMenuActions(QMenu* view) {
    QMenu* active = view->addMenu(tr("Active Editor"));
    softWrapAction_ = add(active, tr("Soft-Wrap"), {}, [this] {
        if (CodeEditor* editor = hooks_.currentEditor()) {
            editor->setLineWrapMode(softWrapAction_->isChecked() ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        }
    });
    softWrapAction_->setCheckable(true);
}

void EditingTools::addStatusWidgets(QStatusBar* statusBar) {
    lineSeparatorButton_ = indicator(statusBar, tr("Line separator"));
    encodingButton_ = indicator(statusBar, tr("File encoding"));
    languageButton_ = indicator(statusBar, tr("Language of this file"));
    indentButton_ = indicator(statusBar, tr("Indentation"));
    auto* separators = new QMenu(lineSeparatorButton_);
    connect(separators, &QMenu::aboutToShow, this, [this, separators] { populateLineSeparatorMenu(separators); });
    lineSeparatorButton_->setMenu(separators);
    auto* encodings = new QMenu(encodingButton_);
    QMenu* reload = encodings->addMenu(tr("Reload with Encoding"));
    QMenu* convert = encodings->addMenu(tr("Convert to Encoding"));
    connect(reload, &QMenu::aboutToShow, this, [this, reload] { populateEncodingMenu(reload, true); });
    connect(convert, &QMenu::aboutToShow, this, [this, convert] { populateEncodingMenu(convert, false); });
    encodingButton_->setMenu(encodings);
    auto* languages = new QMenu(languageButton_);
    connect(languages, &QMenu::aboutToShow, this, [this, languages] {
        languages->clear();
        for (const LanguageDefinition& language : LanguageRegistry::instance().languages()) {
            languages->addAction(language.name, this, [this, id = language.id] {
                if (CodeEditor* editor = hooks_.currentEditor()) {
                    editor->setLanguage(id);
                    updateIndicators();
                }
            });
        }
    });
    languageButton_->setMenu(languages);
    auto* indent = new QMenu(indentButton_);
    indent->addAction(tr("Convert Indentation to Spaces"), this, onEditor([](CodeEditor* editor) {
        text_actions::apply(editor, Scope::SelectionOrDocument, [](const QString& value) {
            return std::optional<QString>(text::indentationToSpaces(value, CodeEditor::kIndentWidth));
        });
    }));
    indentButton_->setMenu(indent);
    for (QToolButton* button : {indentButton_, lineSeparatorButton_, encodingButton_, languageButton_}) {
        statusBar->addPermanentWidget(button);
    }
    updateIndicators();
}

void EditingTools::updateIndicators() {
    CodeEditor* editor = current_;
    for (QToolButton* button : {lineSeparatorButton_, encodingButton_, languageButton_, indentButton_}) {
        if (button != nullptr) {
            button->setVisible(editor != nullptr);
        }
    }
    if (editor == nullptr || lineSeparatorButton_ == nullptr) {
        return;
    }
    lineSeparatorButton_->setText(lineSeparatorName(editor->lineSeparator()));
    encodingButton_->setText(editor->encodingName());
    const LanguageDefinition* language = LanguageRegistry::instance().byId(editor->languageId());
    languageButton_->setText(language != nullptr ? language->name : tr("Plain text"));
    // 縮排：看第一個有縮排的行 / Indentation: judged from the first indented line.
    const bool tabs = editor->currentText().contains(QStringLiteral("\n\t"));
    indentButton_->setText(tabs ? tr("Tab") : tr("%n spaces", nullptr, editor->indentWidth()));
    if (softWrapAction_ != nullptr) {
        softWrapAction_->setChecked(editor->lineWrapMode() != QPlainTextEdit::NoWrap);
    }
}

QVariantMap EditingTools::editorState(CodeEditor* editor) {
    if (editor->isLoading() && editor->property("pendingSession").isValid()) {
        return editor->property("pendingSession").toMap();
    }
    QVariantList folded;
    for (const int line : editor->folding()->foldedLines()) {
        folded.append(line);
    }
    const auto position = editor->lspPosition(editor->textCursor().position());
    return {{QStringLiteral("line"), position.line},
            {QStringLiteral("column"), position.character},
            {QStringLiteral("scroll"), editor->verticalScrollBar()->value()},
            {QStringLiteral("folded"), folded}};
}

void EditingTools::restoreEditorState(CodeEditor* editor, const QVariantMap& state) {
    if (state.isEmpty()) {
        return;
    }
    if (editor->isLoading()) {
        auto* primary = editor->isSecondaryView() ? editor->primaryEditor() : editor;
        editor->setProperty("pendingSession", state);
        connect(primary, &CodeEditor::fileLoaded, editor, [editor] {
            const auto pending = editor->property("pendingSession").toMap();
            editor->setProperty("pendingSession", {});
            restoreEditorState(editor, pending);
        }, Qt::SingleShotConnection);
        return;
    }
    if (editor->isPaged()) {
        editor->goTo({state.value(QStringLiteral("line")).toInt(), state.value(QStringLiteral("column")).toInt()});
        return;
    }
    const QVariantList folded = state.value(QStringLiteral("folded")).toList();
    if (!folded.isEmpty()) {
        editor->folding()->updateNow();
        for (const QVariant& line : folded) {
            editor->folding()->fold(line.toInt());
        }
    }
    QTextCursor cursor = editor->textCursor();
    const QTextBlock block = editor->document()->findBlockByNumber(state.value(QStringLiteral("line")).toInt());
    if (block.isValid()) {
        cursor.setPosition(block.position() + std::min(state.value(QStringLiteral("column")).toInt(), block.length() - 1));
        editor->setTextCursor(cursor);
    }
    editor->verticalScrollBar()->setValue(state.value(QStringLiteral("scroll")).toInt());
}

bool EditingTools::eventFilter(QObject* watched, QEvent* event) {
    // 從檔案總管拖進來的檔案：檔案開成分頁，資料夾開成專案（編輯區與視窗都收）
    // Files dragged in from Explorer: files open as tabs, folders as projects (over editors or the window).
    if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove) {
        auto* drag = static_cast<QDropEvent*>(event);
        if (!localFiles(drag->mimeData()).isEmpty()) {
            drag->acceptProposedAction();
            return true;
        }
    } else if (event->type() == QEvent::Drop) {
        auto* drop = static_cast<QDropEvent*>(event);
        const QStringList paths = localFiles(drop->mimeData());
        if (!paths.isEmpty()) {
            drop->acceptProposedAction();
            for (const QString& path : paths) {
                if (!QFileInfo(path).isDir()) {
                    hooks_.openFile(path);
                } else if (drop->source() == nullptr) {
                    // 從專案樹拖來的資料夾只是沒對準，不該換掉專案 / A folder dragged from the project tree only missed its target, so the project stays.
                    hooks_.openProject(path);
                }
            }
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

}  // namespace je
