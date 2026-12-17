// EditorLsp 的快速修正、參數提示與摺疊區段。
// The quick fixes, parameter info and folding ranges of EditorLsp.

#include "ui/EditorLsp.h"

#include "core/LspClient.h"
#include "ui/CodeEditor.h"
#include "ui/LinterLsp.h"
#include "ui/SignatureHelpPopup.h"

#include <QJsonArray>
#include <QMenu>
#include <QTimer>

namespace je {

namespace {

// 游標移動後多久更新參數提示；夠短到跟得上，又不會每個按鍵都送請求
// How soon parameter info follows the caret: quick enough to keep up, without a request per key.
constexpr int kSignatureRefreshMs = 120;
constexpr int kTriggerInvoked = 1;
constexpr int kTriggerCharacter = 2;
constexpr int kTriggerContentChange = 3;

}  // namespace

void EditorLsp::setupSignatureHelp() {
    signaturePopup_ = new SignatureHelpPopup(editor_);
    signatureTimer_ = new QTimer(this);
    signatureTimer_->setSingleShot(true);
    signatureTimer_->setInterval(kSignatureRefreshMs);
    connect(signatureTimer_, &QTimer::timeout, this, [this] { requestSignatureHelp(QString()); });
    connect(editor_, &CodeEditor::typed, this, &EditorLsp::onSignatureTyped);
    // 提示開著時才跟著游標更新；關著時移動游標不花任何成本
    // Only an open popup follows the caret; with it closed, moving costs nothing.
    connect(editor_, &CodeEditor::cursorMoved, this, [this] {
        if (signaturePopup_->isVisible()) {
            signatureTimer_->start();
        }
    });
}

void EditorLsp::onSignatureTyped(const QString& text) {
    if (text == QStringLiteral(")")) {
        signaturePopup_->hide();
        return;
    }
    if (client_ != nullptr && client_->signatureTriggers().contains(text)) {
        requestSignatureHelp(text);
    }
}

void EditorLsp::showSignatureHelp() {
    requestSignatureHelp(QString());
}

void EditorLsp::requestSignatureHelp(const QString& triggerCharacter) {
    if (!ready() || !client_->supports("signatureHelpProvider")) {
        return;
    }
    if (signatureRequest_ >= 0) {
        client_->cancelRequest(signatureRequest_);
    }
    const bool retrigger = signaturePopup_->isVisible();
    QJsonObject context{{"triggerKind", !triggerCharacter.isEmpty() ? kTriggerCharacter
                                        : retrigger                 ? kTriggerContentChange
                                                                    : kTriggerInvoked},
                        {"isRetrigger", retrigger}};
    if (!triggerCharacter.isEmpty()) {
        context.insert("triggerCharacter", triggerCharacter);
    }
    QJsonObject params = positionParams(editor_->textCursor().position());
    params.insert("context", context);
    signatureRequest_ = client_->request("textDocument/signatureHelp", params, this,
                                         [this](const QJsonValue& result, const QJsonObject& error) {
                                             signatureRequest_ = -1;
                                             if (error.isEmpty() && editor_->hasFocus()) {
                                                 signaturePopup_->showHelp(parseSignatureHelp(result));
                                             } else {
                                                 signaturePopup_->hide();
                                             }
                                         });
}

void EditorLsp::showCodeActions() {
    LinterLsp* linter = editor_->findChild<LinterLsp*>(QString(), Qt::FindDirectChildrenOnly);
    const bool primary = ready() && client_->supports("codeActionProvider");
    if (!primary && (linter == nullptr || !linter->isReady())) {
        emit message(tr("The language server offers no quick fixes"));
        return;
    }
    // 範圍是選取或游標；context 放這一行上的診斷，伺服器才能提出對應的修正
    // The range is the selection or the caret; the context carries this line's diagnostics, so the
    // server can offer the matching fixes.
    const QTextCursor cursor = editor_->textCursor();
    const LspRange range{editor_->lspPosition(cursor.selectionStart()), editor_->lspPosition(cursor.selectionEnd())};
    QJsonArray diagnostics;
    for (const Diagnostic& diagnostic : editor_->diagnostics()) {
        if (diagnostic.range.start.line <= range.end.line && diagnostic.range.end.line >= range.start.line) {
            diagnostics.append(toJson(diagnostic));
        }
    }
    const QJsonObject params{{"textDocument", documentId()},
                             {"range", toJson(range)},
                             {"context", QJsonObject{{"diagnostics", diagnostics}, {"triggerKind", kTriggerInvoked}}}};
    // 主要伺服器的修正在前，檢查伺服器（ruff）的接在後面 / The primary server's fixes first, then the linter's (ruff).
    const auto withLinter = [this, linter, range, diagnostics](QList<CodeActionEntry> actions) {
        const int primaryCount = static_cast<int>(actions.size());
        if (linter == nullptr || !linter->isReady()) {
            chooseCodeAction(actions, primaryCount);
            return;
        }
        const QPointer<LinterLsp> guard(linter);
        linter->requestCodeActions(range, diagnostics, [this, guard, actions, primaryCount](const QList<CodeActionEntry>& more) mutable {
            if (guard != nullptr) {
                actions.append(more);
            }
            chooseCodeAction(actions, primaryCount);
        });
    };
    if (!primary) {
        withLinter({});
        return;
    }
    client_->request("textDocument/codeAction", params, this, [withLinter](const QJsonValue& result, const QJsonObject& error) {
        withLinter(error.isEmpty() ? parseCodeActions(result) : QList<CodeActionEntry>());
    });
}

void EditorLsp::chooseCodeAction(const QList<CodeActionEntry>& actions, int primaryCount) {
    if (actions.isEmpty()) {
        emit message(tr("No quick fixes here"));
        return;
    }
    QMenu menu(editor_);
    for (const CodeActionEntry& action : actions) {
        QAction* item = menu.addAction(action.title);
        item->setData(static_cast<int>(&action - actions.data()));
    }
    menu.setActiveAction(menu.actions().constFirst());
    const QPoint where = editor_->viewport()->mapToGlobal(editor_->cursorRect().bottomLeft());
    if (QAction* chosen = menu.exec(where)) {
        const int index = chosen->data().toInt();
        if (index < primaryCount) {
            applyCodeAction(actions.at(index));
        } else if (auto* linter = editor_->findChild<LinterLsp*>(QString(), Qt::FindDirectChildrenOnly)) {
            linter->applyCodeAction(actions.at(index));
        }
    }
}

void EditorLsp::applyCodeAction(const CodeActionEntry& action) {
    if (client_ == nullptr) {
        return;
    }
    const bool canResolve = client_->capabilities().value("codeActionProvider").toObject().value("resolveProvider").toBool();
    // 有些伺服器先只給標題，選了之後再用 codeAction/resolve 取得編輯
    // Some servers send only titles at first and fill in the edit through codeAction/resolve.
    if (!action.hasEdit && action.command.isEmpty() && canResolve) {
        client_->request("codeAction/resolve", action.raw, this, [this](const QJsonValue& result, const QJsonObject& error) {
            const CodeActionEntry resolved = parseCodeAction(result.toObject());
            if (error.isEmpty() && (resolved.hasEdit || !resolved.command.isEmpty())) {
                applyCodeAction(resolved);
            }
        });
        return;
    }
    if (action.hasEdit) {
        emit workspaceEditRequested(action.edit);
    }
    if (!action.command.isEmpty()) {
        const QJsonObject params{{"command", action.command.value("command")},
                                 {"arguments", action.command.value("arguments")}};
        client_->request("workspace/executeCommand", params, this, [this](const QJsonValue&, const QJsonObject& error) {
            if (!error.isEmpty()) {
                emit message(error.value("message").toString());
            }
        });
    }
}

bool EditorLsp::canFold() const {
    return ready() && client_->supports("foldingRangeProvider");
}

void EditorLsp::requestFoldingRanges(std::function<void(const QList<FoldRange>&)> handler) {
    if (!canFold()) {
        return;
    }
    client_->request("textDocument/foldingRange", QJsonObject{{"textDocument", documentId()}}, this,
                     [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
                         if (error.isEmpty()) {
                             handler(parseFoldingRanges(result));
                         }
                     });
}

}  // namespace je
