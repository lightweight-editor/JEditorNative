// EditorLsp 給重構用的回呼式請求：定義、參照、整理 import、範圍排版。
// The callback requests EditorLsp offers refactorings: definitions, references, organising imports
// and range formatting.

#include "ui/EditorLsp.h"

#include "core/LspClient.h"
#include "ui/CodeEditor.h"
#include "ui/LinterLsp.h"

#include <QJsonArray>
#include <QPointer>

namespace je {

void EditorLsp::requestDefinition(int position, std::function<void(const QList<LspLocation>&)> handler) {
    if (!ready() || !client_->supports("definitionProvider")) {
        handler({});
        return;
    }
    client_->request("textDocument/definition", positionParams(position), this,
                     [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
                         handler(error.isEmpty() ? parseLocations(result) : QList<LspLocation>());
                     });
}

bool EditorLsp::requestReferences(int position, std::function<void(const QList<LspLocation>&)> handler) {
    if (!ready() || !client_->supports("referencesProvider")) {
        return false;
    }
    QJsonObject params = positionParams(position);
    params.insert("context", QJsonObject{{"includeDeclaration", false}});
    client_->request("textDocument/references", params, this,
                     [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
                         handler(error.isEmpty() ? parseLocations(result) : QList<LspLocation>());
                     });
    return true;
}

void EditorLsp::requestOrganizeImports(std::function<void(const QHash<QString, QList<LspTextEdit>>&)> handler) {
    const auto fromLinter = [link = QPointer(linter()), handler] {
        if (link != nullptr && link->isReady()) {
            link->requestOrganizeImports(handler);
        } else {
            handler({});
        }
    };
    if (!ready() || !client_->supports("codeActionProvider")) {
        fromLinter();
        return;
    }
    const LspPosition end = editor_->lspPosition(editor_->document()->characterCount() - 1);
    const QJsonObject params{{"textDocument", documentId()},
                             {"range", toJson(LspRange{{0, 0}, end})},
                             {"context", QJsonObject{{"diagnostics", QJsonArray()}, {"only", QJsonArray{"source.organizeImports"}}}}};
    client_->request("textDocument/codeAction", params, this,
                     [fromLinter, handler](const QJsonValue& result, const QJsonObject& error) {
                         for (const CodeActionEntry& action : error.isEmpty() ? parseCodeActions(result) : QList<CodeActionEntry>()) {
                             if (action.hasEdit && action.kind.startsWith(QStringLiteral("source.organizeImports"))) {
                                 handler(action.edit);
                                 return;
                             }
                         }
                         // 主要伺服器（例如 basedpyright）不會整理 import 時交給 ruff
                         // When the primary server (basedpyright, say) cannot organise imports, ruff does.
                         fromLinter();
                     });
}

bool EditorLsp::requestRangeFormatting(const LspRange& range, std::function<void(const QList<LspTextEdit>&)> handler) {
    if (!ready() || !client_->supports("documentRangeFormattingProvider")) {
        return false;
    }
    const QJsonObject params{{"textDocument", documentId()},
                             {"range", toJson(range)},
                             // 和整檔排版一樣用這個檔案的縮排（.editorconfig、Tab）/ The file's own indentation, as whole-file formatting uses.
                             {"options", QJsonObject{{"tabSize", editor_->indentWidth()}, {"insertSpaces", !editor_->usesTabs()}}}};
    client_->request("textDocument/rangeFormatting", params, this,
                     [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
                         handler(error.isEmpty() ? parseTextEdits(result) : QList<LspTextEdit>());
                     });
    return true;
}

}  // namespace je
