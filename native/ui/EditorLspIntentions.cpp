// EditorLsp 給合併意圖選單用的請求：程式碼動作、參數名稱與 hover 文字。
// EditorLsp requests for the combined intention menu: code actions, parameter names and hover text.

#include "ui/EditorLsp.h"

#include "core/LspClient.h"
#include "core/LspFeatures.h"
#include "ui/CodeEditor.h"
#include "ui/LinterLsp.h"

#include <QPointer>

namespace je {

namespace {

constexpr int kTriggerInvoked = 1;

}  // namespace

LinterLsp* EditorLsp::linter() const {
    // 檢查伺服器只掛在主要編輯器上；分割檢視是同一份文件，借用它的
    // The linter hangs off the primary editor only; a split view shows the same document and borrows it.
    const CodeEditor* owner = editor_->isSecondaryView() ? editor_->primaryEditor() : editor_;
    return owner != nullptr ? owner->findChild<LinterLsp*>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
}

QList<QPointer<LspClient>> EditorLsp::extraClients(const QString& provider) const {
    const LinterLsp* link = linter();
    return link != nullptr ? link->clientsWith(provider) : QList<QPointer<LspClient>>();
}

LspClient* EditorLsp::formattingClient() const {
    // 外掛指定了排版的附加伺服器（例如 ESLint）時只用它，不和主要伺服器的結果混用
    // When a plugin designates an additional server to format (ESLint, say), only it formats; results are never mixed.
    if (const LinterLsp* link = linter()) {
        if (LspClient* client = link->formattingClient()) {
            return client;
        }
    }
    return supports(QStringLiteral("documentFormattingProvider")) ? client_.data() : nullptr;
}

bool EditorLsp::requestCodeActions(std::function<void(const QList<CodeActionEntry>&)> handler) {
    LinterLsp* link = linter();
    const bool primary = ready() && client_->supports("codeActionProvider");
    const bool secondary = link != nullptr && link->isReady();
    if (!primary && !secondary) {
        return false;
    }
    // 範圍是選取或游標；context 放這幾行上的診斷，伺服器才能提出對應的修正
    // The range is the selection or the caret; the context carries these lines' diagnostics, so the
    // servers can offer the matching fixes.
    const QTextCursor cursor = editor_->textCursor();
    const LspRange range{editor_->lspPosition(cursor.selectionStart()), editor_->lspPosition(cursor.selectionEnd())};
    QJsonArray diagnostics;
    for (const Diagnostic& diagnostic : editor_->diagnostics()) {
        if (diagnostic.range.start.line <= range.end.line && diagnostic.range.end.line >= range.start.line) {
            diagnostics.append(toJson(diagnostic));
        }
    }
    // 主要伺服器的修正在前，檢查伺服器（ruff）的接在後面並標上來源
    // The primary server's fixes first, then the linter's (ruff), marked with where they came from.
    const QPointer<LinterLsp> guard(link);
    auto withLinter = [guard, range, diagnostics, handler = std::move(handler)](QList<CodeActionEntry> actions) {
        if (guard == nullptr || !guard->isReady()) {
            handler(actions);
            return;
        }
        guard->requestCodeActions(range, diagnostics, [actions, handler](QList<CodeActionEntry> more) mutable {
            for (CodeActionEntry& entry : more) {
                entry.fromLinter = true;
            }
            actions.append(more);
            handler(actions);
        });
    };
    if (!primary) {
        withLinter({});
        return true;
    }
    const QJsonObject params{{"textDocument", documentId()},
                             {"range", toJson(range)},
                             {"context", QJsonObject{{"diagnostics", diagnostics}, {"triggerKind", kTriggerInvoked}}}};
    client_->request("textDocument/codeAction", params, this,
                     [withLinter = std::move(withLinter)](const QJsonValue& result, const QJsonObject& error) {
                         withLinter(error.isEmpty() ? parseCodeActions(result) : QList<CodeActionEntry>());
                     });
    return true;
}

bool EditorLsp::requestSignatureParameters(int position, std::function<void(const QStringList&)> handler) {
    if (!ready() || !client_->supports("signatureHelpProvider")) {
        return false;
    }
    client_->request("textDocument/signatureHelp", positionParams(position), this,
                     [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
                         QStringList labels;
                         const SignatureHelpResult help = error.isEmpty() ? parseSignatureHelp(result) : SignatureHelpResult();
                         if (!help.isEmpty()) {
                             const SignatureInfo& signature = help.signatures.value(help.activeSignature, help.signatures.first());
                             for (const auto& [start, end] : signature.parameters) {
                                 labels.append(signature.label.mid(start, end - start));
                             }
                         }
                         handler(labels);
                     });
    return true;
}

bool EditorLsp::requestHoverText(int position, std::function<void(const QString&)> handler) {
    if (!ready() || !client_->supports("hoverProvider")) {
        return false;
    }
    client_->request("textDocument/hover", positionParams(position), this,
                     [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
                         handler(error.isEmpty() ? parseHoverText(result) : QString());
                     });
    return true;
}

}  // namespace je
