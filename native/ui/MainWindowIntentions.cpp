// MainWindow 的 Python 意圖動作：合併的 Alt+Enter 選單、Surround With、Unwrap/Remove、Complete Current Statement。
// The Python intentions of MainWindow: the combined Alt+Enter menu, Surround With, Unwrap/Remove and
// Complete Current Statement.

#include "ui/MainWindow.h"

#include "core/LspFeatures.h"
#include "core/Settings.h"
#include "syntax/PythonEditing.h"
#include "syntax/PythonIntentions.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/EditorAssist.h"
#include "ui/EditorLsp.h"
#include "ui/PythonTypingAssist.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QInputDialog>
#include <QMessageBox>
#include <QMenu>
#include <QPointer>
#include <QStatusBar>
#include <QTimer>

#include <memory>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
// 語言伺服器太慢時不無限等：時間到就先用手上有的項目開選單
// Do not wait forever for a slow language server: open the menu with what has arrived.
constexpr int kMenuTimeoutMs = 1500;
constexpr char kDocstringFormatKey[] = "python/docstringFormat";
// 助記鍵只有 1 到 9 / Mnemonics run from 1 to 9 only.
constexpr qsizetype kDigitMnemonics = 9;

const TSTree* pythonTree(CodeEditor* editor) {
    return editor->languageId() == "python" && editor->syntaxTree() != nullptr ? editor->syntaxTree()->completeTree() : nullptr;
}

void applyOffer(CodeEditor* editor, const IntentionOffer& offer) {
    if (!offer.clipboard.isEmpty()) {
        QGuiApplication::clipboard()->setText(offer.clipboard);
        return;
    }
    QList<SourceEdit> edits = offer.edits;
    std::sort(edits.begin(), edits.end(), [](const SourceEdit& left, const SourceEdit& right) { return left.start > right.start; });
    QTextCursor cursor(editor->document());
    cursor.beginEditBlock();
    for (const SourceEdit& edit : edits) {
        cursor.setPosition(edit.start);
        cursor.setPosition(edit.end, QTextCursor::KeepAnchor);
        cursor.insertText(edit.text);
    }
    cursor.endEditBlock();
    if (offer.caret >= 0) {
        cursor.setPosition(std::min(offer.caret, editor->document()->characterCount() - 1));
        if (offer.selectionLength > 0) {
            cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor, offer.selectionLength);
        }
        editor->setTextCursor(cursor);
    }
    editor->setFocus();
}

// 一次 Alt+Enter 收集中的結果：伺服器的回應都到了（或逾時）才開選單
// The results gathered for one Alt+Enter: the menu opens once every answer is in, or on timeout.
struct PendingIntentions {
    QPointer<CodeEditor> editor;
    QPointer<EditorLsp> lsp;
    QList<CodeActionEntry> actions;
    QList<IntentionOffer> offers;
    std::optional<ImportBinding> binding;
    QList<int> highlights;
    QMetaObject::Connection analysis;
    QString path;
    int position = 0;
    int revision = 0;
    int waiting = 0;
    bool shown = false;

    bool current() const {
        return editor && editor->isVisible() && editor->filePath() == path && editor->textRevision() == revision
               && editor->textCursor().position() == position;
    }
};

void promptForAlias(const std::shared_ptr<PendingIntentions>& pending) {
    const QString title = QCoreApplication::translate("PythonIntentions", "Add import alias…");
    bool accepted = false;
    const QString alias = QInputDialog::getText(pending->editor, title,
        QCoreApplication::translate("PythonIntentions", "Alias for %1").arg(pending->binding->name),
        QLineEdit::Normal, {}, &accepted).trimmed();
    if (!accepted || !pending->current()) {
        return;
    }
    const auto offer = addImportAlias(pythonTree(pending->editor), pending->editor->currentText(),
                                      *pending->binding, pending->highlights, alias);
    if (offer) {
        applyOffer(pending->editor, *offer);
    } else {
        QMessageBox::warning(pending->editor, title, QCoreApplication::translate(
            "PythonIntentions", "Use a valid, unused Python name and check for duplicate imports."));
    }
}

void showIntentionMenu(const std::shared_ptr<PendingIntentions>& pending) {
    if (pending->shown) {
        return;
    }
    pending->shown = true;
    QObject::disconnect(pending->analysis);
    if (!pending->current()) {
        return;
    }
    CodeEditor* editor = pending->editor;
    QMenu menu(editor);
    std::stable_sort(pending->actions.begin(), pending->actions.end(),
                     [](const CodeActionEntry& left, const CodeActionEntry& right) { return left.preferred && !right.preferred; });
    for (qsizetype i = 0; i < pending->actions.size(); ++i) {
        menu.addAction(pending->actions[i].title)->setData(static_cast<int>(i));
    }
    if (!pending->actions.isEmpty() && !pending->offers.isEmpty()) {
        menu.addSeparator();
    }
    for (qsizetype i = 0; i < pending->offers.size(); ++i) {
        menu.addAction(pending->offers[i].title)->setData(static_cast<int>(pending->actions.size() + i));
    }
    if (pending->binding && pending->highlights.contains(pending->binding->start)) {
        menu.addAction(QCoreApplication::translate("PythonIntentions", "Add import alias…"))->setData(-1);
    }
    if (auto* assist = EditorAssist::forView(editor)) {
        assist->addActions(menu, editor, editor->textCursor().position());
    }
    if (menu.isEmpty()) {
        menu.addAction(QCoreApplication::translate("je::MainWindow", "No intentions here"))->setEnabled(false);
    }
    menu.setActiveAction(menu.actions().constFirst());
    QAction* chosen = menu.exec(editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()));
    if (chosen == nullptr || !chosen->data().isValid() || !pending->current()) {
        return;
    }
    const int index = chosen->data().toInt();
    if (index < 0) {
        promptForAlias(pending);
    } else if (index < pending->actions.size()) {
        if (pending->lsp != nullptr) {
            pending->lsp->applyCodeAction(pending->actions[index]);
        }
    } else {
        applyOffer(pending->editor, pending->offers[index - pending->actions.size()]);
    }
}

void finishOne(const std::shared_ptr<PendingIntentions>& pending) {
    if (--pending->waiting <= 0) {
        showIntentionMenu(pending);
    }
}

// 需要型別或參數名的意圖動作：問語言伺服器 / Intentions that need types or parameter names ask the server.
void requestServerIntentions(const std::shared_ptr<PendingIntentions>& pending, int position) {
    CodeEditor* editor = pending->editor;
    EditorLsp* lsp = pending->lsp;
    const TSTree* tree = pythonTree(editor);
    if (tree == nullptr || lsp == nullptr) {
        return;
    }
    pending->binding = importBindingAt(tree, editor->currentText(), position);
    if (pending->binding) {
        ++pending->waiting;
        if (!lsp->requestDocumentHighlights(pending->binding->start, [pending](const QList<LspRange>& ranges) {
                if (pending->editor && !pending->shown && pending->editor->textRevision() == pending->revision) {
                    for (const auto& range : ranges) {
                        pending->highlights.append(pending->editor->positionAt(range.start));
                    }
                }
                finishOne(pending);
            })) {
            --pending->waiting;
        }
        return;
    }
    if (const std::optional<int> open = pythonCallArgumentsStart(tree, position)) {
        ++pending->waiting;
        if (!lsp->requestSignatureParameters(*open, [pending, position](const QStringList& labels) {
                const TSTree* current = pending->editor != nullptr ? pythonTree(pending->editor) : nullptr;
                const QStringList names = keywordParameterNames(labels);
                if (current != nullptr && !names.isEmpty()) {
                    const QString& text = pending->editor->currentText();
                    for (const auto& result : {addKeywordArgumentNames(current, text, position, names),
                                               removeKeywordArgumentNames(current, text, position, names)}) {
                        if (result) {
                            pending->offers.append(*result);
                        }
                    }
                }
                finishOne(pending);
            })) {
            --pending->waiting;
        }
    }
    if (const std::optional<int> variable = annotatableVariableAt(tree, editor->currentText(), position)) {
        ++pending->waiting;
        if (!lsp->requestHoverText(*variable, [pending, position](const QString& hover) {
                const std::optional<QString> type = hoverVariableType(hover);
                const TSTree* current = pending->editor != nullptr ? pythonTree(pending->editor) : nullptr;
                if (type && current != nullptr) {
                    if (const auto result = annotateVariable(current, pending->editor->currentText(), position, *type)) {
                        pending->offers.append(*result);
                    }
                }
                finishOne(pending);
            })) {
            --pending->waiting;
        }
    }
}

void chooseAndApply(CodeEditor* editor, const QList<IntentionOffer>& options) {
    if (options.isEmpty()) {
        return;
    }
    QMenu menu(editor);
    for (qsizetype i = 0; i < options.size(); ++i) {
        // 像 PyCharm 一樣用數字當助記鍵 / Numbers as mnemonics, as PyCharm does.
        const QString mnemonic = i < kDigitMnemonics ?QStringLiteral("&%1. ").arg(i + 1) : QString();
        menu.addAction(mnemonic + options[i].title)->setData(static_cast<int>(i));
    }
    menu.setActiveAction(menu.actions().constFirst());
    if (QAction* chosen = menu.exec(editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()))) {
        applyOffer(editor, options[chosen->data().toInt()]);
    }
}

}  // namespace

void MainWindow::createIntentionActions(QMenu* code) {
    addAction(code, tr("Edit Injected Code…"), QKeySequence(), [this] {
        auto* view = currentEditor();
        if (auto* assist = EditorAssist::forView(view)) {
            assist->editFragment(view, view->textCursor().position(),
                                 [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
        }
    });
    addAction(code, tr("Next Typo"), QKeySequence(Qt::CTRL | Qt::Key_Semicolon), [this] {
        if (auto* assist = EditorAssist::forView(currentEditor())) {
            assist->nextTypo(currentEditor(), [this](const QString& text) { statusBar()->showMessage(text, kStatusMessageMs); });
        } else {
            statusBar()->showMessage(tr("Spelling is off or unavailable for this file"), kStatusMessageMs);
        }
    });
    addAction(code, tr("Surround With…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_T), [this] { showSurroundWith(); });
    addAction(code, tr("Unwrap/Remove…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Delete), [this] { showUnwrap(); });
    addAction(code, tr("Complete Current Statement"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Return),
              [this] { completeStatement(); });
}

void MainWindow::showIntentionActions() {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr) {
        return;
    }
    auto pending = std::make_shared<PendingIntentions>();
    pending->editor = editor;
    pending->path = editor->filePath();
    pending->position = editor->textCursor().position();
    pending->revision = editor->textRevision();
    pending->lsp = currentLsp();
    const int position = pending->position;
    if (const TSTree* tree = pythonTree(editor)) {
        IntentionContext context;
        context.filePath = editor->filePath();
        context.projectRoot = projectRoot_;
        context.docstringStyle = openSettings()->value(QLatin1StringView(kDocstringFormatKey), QStringLiteral("rest")).toString();
        pending->offers = pythonIntentions(tree, editor->currentText(), position, context);
    }
    pending->waiting = 1;
    if (auto* assist = EditorAssist::forView(editor); assist && assist->requestNow()) {
        ++pending->waiting;
        pending->analysis = connect(assist, &EditorAssist::updated, editor, [pending] { finishOne(pending); }, Qt::SingleShotConnection);
    }
    if (pending->lsp != nullptr && pending->lsp->requestCodeActions([pending](const QList<CodeActionEntry>& actions) {
            pending->actions = actions;
            finishOne(pending);
        })) {
        ++pending->waiting;
    }
    requestServerIntentions(pending, position);
    QTimer::singleShot(kMenuTimeoutMs, editor, [pending] { showIntentionMenu(pending); });
    finishOne(pending);
}

void MainWindow::showSurroundWith() {
    CodeEditor* editor = currentEditor();
    if (editor == nullptr || editor->languageId() != "python") {
        statusBar()->showMessage(tr("Surround With is available in Python files"), kStatusMessageMs);
        return;
    }
    const QTextCursor cursor = editor->textCursor();
    chooseAndApply(editor, pythonSurroundOptions(editor->currentText(), cursor.selectionStart(), cursor.selectionEnd()));
}

void MainWindow::showUnwrap() {
    CodeEditor* editor = currentEditor();
    const TSTree* tree = editor != nullptr ? pythonTree(editor) : nullptr;
    if (tree == nullptr) {
        return;
    }
    const QList<IntentionOffer> options = pythonUnwrapOptions(tree, editor->currentText(), editor->textCursor().position());
    if (options.isEmpty()) {
        statusBar()->showMessage(tr("Nothing to unwrap here"), kStatusMessageMs);
        return;
    }
    chooseAndApply(editor, options);
}

void MainWindow::completeStatement() {
    if (CodeEditor* editor = currentEditor(); editor != nullptr && editor->languageId() == "python") {
        applyOffer(editor, pythonCompleteStatement(editor->currentText(), editor->textCursor().position()));
    }
}

void MainWindow::attachPythonAssists(CodeEditor* editor) {
    new PythonTypingAssist(editor);
}

}  // namespace je
