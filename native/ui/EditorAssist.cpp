#include "ui/EditorAssist.h"

#include "core/EditorViewOptions.h"
#include "syntax/RuleHighlighter.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/CodeVision.h"
#include "ui/EditorLsp.h"
#include "ui/FragmentEditor.h"
#include "ui/Theme.h"

#include <QContextMenuEvent>
#include <QMenu>
#include <QtConcurrentRun>

#include <tree_sitter/api.h>

#include <algorithm>

namespace je {

namespace {

constexpr int kTypingDelayMs = 400;

}  // namespace

EditorAssist::EditorAssist(CodeEditor* primary) : QObject(primary), primary_(primary) {
    delay_.setInterval(kTypingDelayMs);
    delay_.setSingleShot(true);
    connect(&delay_, &QTimer::timeout, this, &EditorAssist::start);
    connect(&worker_, &QFutureWatcherBase::finished, this, &EditorAssist::finished);
    connect(primary->mirror(), &DocumentMirror::changed, this, &EditorAssist::invalidate);
    connect(primary->mirror(), &DocumentMirror::reset, this, &EditorAssist::invalidate);
    connect(primary, &CodeEditor::largeFileModeEntered, this, &EditorAssist::invalidate);
    connect(primary, &CodeEditor::languageChanged, this, &EditorAssist::invalidate);
    connect(primary, &CodeEditor::pathChanged, this, &EditorAssist::invalidate);
    connect(primary, &CodeEditor::saved, this, [this] {
        if (requested_.path != primary_->filePath()) {
            invalidate();
        }
    });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &EditorAssist::applyAll);
}

EditorAssist::~EditorAssist() {
    cancel_.request_stop();
}

EditorAssist* EditorAssist::forView(CodeEditor* view) {
    if (view == nullptr) {
        return nullptr;
    }
    CodeEditor* owner = view->isSecondaryView() ? view->primaryEditor() : view;
    return owner->findChild<EditorAssist*>(QString(), Qt::FindDirectChildrenOnly);
}

void EditorAssist::attach(CodeEditor* view) {
    view->installEventFilter(this);
    view->viewport()->installEventFilter(this);
    if (view->isVisible()) {
        visibilityChanged(view, true);
    }
}

void EditorAssist::configure(const EditorViewOptions& options) {
    const QSet<QString> accepted(options.acceptedWords.cbegin(), options.acceptedWords.cend());
    if (spelling_ != options.spelling || injections_ != options.injections || accepted != accepted_
        || separators_ != options.methodSeparators || codeVision_ != options.codeVision) {
        codeVision_ = options.codeVision;
        separators_ = options.methodSeparators;
        injections_ = options.injections;
        spelling_ = options.spelling;
        accepted_ = accepted;
        invalidate();
    }
}

EditorAssist::Stamp EditorAssist::stamp() const {
    return {primary_->textRevision(), primary_->languageId(), primary_->filePath()};
}

bool EditorAssist::available() const {
    const auto language = primary_->languageId();
    const bool enabled = spelling_ || (injections_ && (language == "python" || language == "markdown"))
                         || ((separators_ || codeVision_) && language == "python");
    return enabled && !visible_.isEmpty() && !primary_->isLargeFile() && !primary_->isLoading()
           && !primary_->isPaged() && primary_->currentText().size() <= AnalysisSnapshot::kMaxChars;
}

bool EditorAssist::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Show || event->type() == QEvent::Hide) {
        if (auto* view = qobject_cast<CodeEditor*>(watched)) {
            visibilityChanged(view, event->type() == QEvent::Show);
        }
    } else if (event->type() == QEvent::ContextMenu && phase_ == Phase::Ready) {
        if (auto* view = qobject_cast<CodeEditor*>(watched->parent())) {
            return contextMenu(view, event);
        }
    }
    return false;
}

void EditorAssist::visibilityChanged(CodeEditor* view, bool visible) {
    visible_.removeAll(nullptr);
    visible_.removeAll(view);
    if (visible) {
        visible_.append(view);
        if (phase_ == Phase::Ready) {
            apply(view);
        } else {
            schedule();
        }
    } else {
        if (commandView_ == view) {
            disconnect(command_);
        }
        view->setHighlightLayer(CodeEditor::HighlightLayer::Assistance, {});
        if (visible_.isEmpty()) {
            invalidate();
        }
    }
    if (vision_) {
        vision_->setViews(visible_);
    }
}

void EditorAssist::invalidate() {
    disconnect(command_);
    delay_.stop();
    if (vision_) {
        const bool keepSpace = codeVision_ && available() && primary_->languageId() == "python";
        vision_->clear(keepSpace);
    }
    if (phase_ == Phase::Running) {
        cancel_.request_stop();
        return;
    }
    if (phase_ == Phase::Ready) {
        result_ = {};
        applyAll();
    }
    phase_ = Phase::Idle;
    schedule();
}

void EditorAssist::schedule() {
    if (phase_ == Phase::Idle && available()) {
        phase_ = Phase::Waiting;
        delay_.start();
    }
}

bool EditorAssist::requestNow() {
    if (phase_ == Phase::Waiting) {
        delay_.stop();
        start();
    }
    return phase_ == Phase::Running;
}

bool EditorAssist::deferUntilReady(CodeEditor* view, std::function<void()> command) {
    disconnect(command_);
    if (!requestNow()) {
        return false;
    }
    // 快速換頁、重新下指令或移動游標都不應把焦點搶回舊位置。
    // A newer command, tab switch or caret movement must not return focus to an old location.
    commandView_ = view;
    const auto caret = view->textCursor().position();
    command_ = connect(this, &EditorAssist::updated, view, [this, view, original = stamp(), caret, command = std::move(command)] {
        if (view->isVisible() && view->textCursor().position() == caret && stamp() == original) {
            command();
        }
    }, Qt::SingleShotConnection);
    return true;
}

void EditorAssist::start() {
    visible_.removeAll(nullptr);
    if (!available()) {
        phase_ = Phase::Idle;
        return;
    }
    requested_ = stamp();
    AnalysisSnapshot input;
    input.path = requested_.path;
    input.language = requested_.language;
    input.revision = requested_.revision;
    input.text = primary_->currentText();
    input.accepted = accepted_ | ignored_;
    input.spelling = spelling_;
    input.injections = injections_;
    input.methodSeparators = separators_;
    input.codeVision = codeVision_;
    if (injections_ && (input.language == "python" || input.language == "markdown")) {
        input.languages = LanguageRegistry::instance().languages();
    }
    if (const auto* syntax = primary_->syntaxTree(); syntax && syntax->tree()) {
        // 語法樹下一次按鍵就會修改；淺拷貝讓工作執行緒獨立走訪。
        // The next keystroke mutates the tree. Give the worker its own shallow copy to traverse.
        input.tree.reset(ts_tree_copy(syntax->tree()), ts_tree_delete);
    } else if (input.language != "markdown") {
        input.rules = HighlightRules::forLanguage(input.language);
    }
    phase_ = Phase::Running;
    cancel_ = std::stop_source();
    worker_.setFuture(QtConcurrent::run(analyzeEditor, std::move(input), cancel_.get_token()));
}

void EditorAssist::finished() {
    phase_ = Phase::Idle;
    visible_.removeAll(nullptr);
    auto current = worker_.future().takeResult();
    if (cancel_.stop_requested() || requested_ != stamp() || !available()) {
        schedule();
        if (command_) {
            requestNow();
        }
        return;
    }
    result_ = std::move(current);
    phase_ = Phase::Ready;
    updateVision();
    applyAll();
    emit updated();
}

void EditorAssist::updateVision() {
    if (!codeVision_) {
        return;
    }
    if (!vision_) {
        auto* lsp = primary_->findChild<EditorLsp*>(QString(), Qt::FindDirectChildrenOnly);
        if (!lsp || result_.definitions.isEmpty()) {
            return;
        }
        vision_ = new CodeVision(primary_, lsp, this);
        connect(vision_, &CodeVision::findUsagesRequested, this, &EditorAssist::findUsagesRequested);
        vision_->setViews(visible_);
    }
    vision_->setDefinitions(result_.definitions);
}

void EditorAssist::applyAll() const {
    for (const auto& view : visible_) {
        if (view) {
            apply(view);
        }
    }
}

void EditorAssist::apply(CodeEditor* view) const {
    auto selections = tokenSelections(view->document(), result_.tokens);
    QTextCharFormat format;
    format.setUnderlineStyle(QTextCharFormat::SpellCheckUnderline);
    format.setUnderlineColor(currentTheme().infoUnderline);
    for (const auto& issue : result_.issues) {
        QTextCursor cursor(view->document());
        cursor.setPosition(issue.start);
        cursor.setPosition(issue.start + static_cast<int>(issue.word.size()), QTextCursor::KeepAnchor);
        selections.append({cursor, format});
    }
    view->setHighlightLayer(CodeEditor::HighlightLayer::Assistance, selections);
    if (separators_) {
        view->viewport()->update();
    }
}

bool EditorAssist::contextMenu(CodeEditor* view, QEvent* event) {
    auto* request = static_cast<QContextMenuEvent*>(event);
    const auto position = request->reason() == QContextMenuEvent::Keyboard ? view->textCursor().position()
                                                                          : view->cursorForPosition(request->pos()).position();
    if (!vision_ && !fragmentAt(position) && std::none_of(result_.issues.cbegin(), result_.issues.cend(), [position](const auto& issue) {
            return position >= issue.start && position <= issue.start + issue.word.size();
        })) {
        return false;
    }
    auto* menu = view->createStandardContextMenu(request->pos());
    const auto before = menu->actions().size();
    addActions(*menu, view, position);
    if (menu->actions().size() == before) {
        delete menu;
        return false;
    }
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->popup(request->globalPos());
    return true;
}

void EditorAssist::addActions(QMenu& menu, CodeEditor* view, int position) {
    if (phase_ != Phase::Ready || requested_ != stamp() || view->isReadOnly()) {
        return;
    }
    if (vision_) {
        vision_->addActions(menu, view, position);
    }
    if (const EmbeddedCode* code = fragmentAt(position)) {
        QAction* before = menu.actions().value(0);
        auto* action = new QAction(FragmentEditor::actionTitle(*code), &menu);
        connect(action, &QAction::triggered, view, [this, view, position, original = requested_] {
            if (stamp() == original) {
                editFragment(view, position, [](const QString&) {});
            }
        });
        menu.insertAction(before, action);
        menu.insertSeparator(before);
    }
    for (const auto& issue : std::as_const(result_.issues)) {
        if (position < issue.start || position > issue.start + issue.word.size()) {
            continue;
        }
        QAction* before = menu.actions().value(0);
        for (const QString& choice : issue.suggestions) {
            auto* action = new QAction(tr("Change “%1” to “%2”").arg(issue.word, choice), &menu);
            connect(action, &QAction::triggered, view, [this, view, issue, choice, original = requested_] {
                if (original == stamp()) {
                    correct(view, issue, choice);
                }
            });
            menu.insertAction(before, action);
        }
        const QString lower = issue.word.toLower();
        auto* ignore = new QAction(tr("Ignore “%1” in this file").arg(issue.word), &menu);
        connect(ignore, &QAction::triggered, this, [this, lower, original = requested_] {
            if (stamp() == original) {
                ignored_.insert(lower);
                invalidate();
            }
        });
        menu.insertAction(before, ignore);
        auto* accept = new QAction(tr("Add “%1” to dictionary").arg(issue.word), &menu);
        connect(accept, &QAction::triggered, this, [this, lower, original = requested_] {
            if (stamp() == original) {
                emit wordAccepted(lower);
            }
        });
        menu.insertAction(before, accept);
        menu.insertSeparator(before);
        break;
    }
}

void EditorAssist::correct(CodeEditor* view, const SpellingIssue& issue, const QString& choice) {
    if (view->isReadOnly()) {
        return;
    }
    QTextCursor cursor(view->document());
    cursor.setPosition(issue.start);
    cursor.setPosition(issue.start + static_cast<int>(issue.word.size()), QTextCursor::KeepAnchor);
    cursor.insertText(choice);
    view->setTextCursor(cursor);
}

const EmbeddedCode* EditorAssist::fragmentAt(int position) const {
    for (const auto& code : result_.fragments) {
        if (position >= code.start && position <= code.end) {
            return &code;
        }
    }
    return nullptr;
}

void EditorAssist::editFragment(CodeEditor* view, int position, std::function<void(const QString&)> showStatus) {
    if (injections_ && available()
        && deferUntilReady(view, [this, view, position, showStatus] { editFragment(view, position, showStatus); })) {
        return;
    }
    const auto* code = fragmentAt(position);
    if (!code || phase_ != Phase::Ready || !injections_ || requested_ != stamp() || view->isReadOnly()) {
        showStatus(tr("Place the caret in a Python string or a Markdown code block with language injection enabled."));
        return;
    }
    auto* dialog = new FragmentEditor(view, *code);
    dialog->show();
}

void EditorAssist::nextTypo(CodeEditor* view, std::function<void(const QString&)> showStatus) {
    if (!spelling_ || !available()) {
        showStatus(tr("Spelling is off or unavailable for this file"));
        return;
    }
    if (deferUntilReady(view, [this, view, showStatus] { nextTypo(view, showStatus); })) {
        return;
    }
    if (result_.issues.isEmpty()) {
        showStatus(tr("No common typos found"));
        return;
    }
    QTextCursor cursor(view->document());
    const auto& issues = result_.issues;
    const auto next = std::find_if(issues.cbegin(), issues.cend(), [position = view->textCursor().selectionEnd()](const auto& issue) {
        return issue.start >= position;
    });
    const auto& issue = next == issues.cend() ? issues.constFirst() : *next;
    cursor.setPosition(issue.start);
    cursor.setPosition(issue.start + static_cast<int>(issue.word.size()), QTextCursor::KeepAnchor);
    view->setTextCursor(cursor);
    view->ensureCursorVisible();
    showStatus(tr("Press Alt+Enter to correct this word"));
}

}  // namespace je
