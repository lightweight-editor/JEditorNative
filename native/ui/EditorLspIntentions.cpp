// EditorLsp 給合併意圖選單用的請求：程式碼動作、參數名稱與 hover 文字。
// EditorLsp requests for the combined intention menu: code actions, parameter names and hover text.

#include "ui/EditorLsp.h"

#include "core/LspClient.h"
#include "core/LspFeatures.h"
#include "ui/CodeEditor.h"

namespace je {

namespace {

constexpr int kTriggerInvoked = 1;

}  // namespace

bool EditorLsp::requestCodeActions(std::function<void(const QList<CodeActionEntry>&)> handler) {
    if (!ready() || !client_->supports("codeActionProvider")) {
        return false;
    }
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
    client_->request("textDocument/codeAction", params, this,
                     [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
                         handler(error.isEmpty() ? parseCodeActions(result) : QList<CodeActionEntry>());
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
