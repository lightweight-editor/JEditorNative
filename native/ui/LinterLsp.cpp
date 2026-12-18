#include "ui/LinterLsp.h"

#include "core/LspClient.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/LspManager.h"

#include <QJsonArray>

namespace je {

namespace {

constexpr int kTriggerInvoked = 1;

}  // namespace

LinterLsp::LinterLsp(CodeEditor* editor, LspManager* manager) : QObject(editor), editor_(editor), manager_(manager) {
    connect(editor_->mirror(), &DocumentMirror::changed, this, &LinterLsp::onChanged);
    connect(editor_->mirror(), &DocumentMirror::reset, this, &LinterLsp::sendFullText);
    connect(editor_, &CodeEditor::saved, this, &LinterLsp::onSaved);
    // 專案樹裡改名和另存新檔一樣，主要伺服器也這樣處理；否則 ruff 會留著舊路徑
    // A rename in the project tree is a Save As, as the primary server treats it; otherwise ruff keeps the old URI.
    connect(editor_, &CodeEditor::pathChanged, this, &LinterLsp::onSaved);
    connect(manager_, &LspManager::linterStarted, this, [this](const QString& languageId, LspClient* client) {
        if (languageId == editor_->languageId() && client != client_) {
            attach(client);
        }
    });
    attach(manager_->linterFor(editor_->languageId()));
}

LinterLsp::~LinterLsp() {
    closeDocument();
}

void LinterLsp::onSaved(const QString& path) {
    if (pathKey(path) != pathKey(openedPath_)) {
        closeDocument();
        attach(manager_->linterFor(editor_->languageId()));
    } else if (opened_ && client_ != nullptr) {
        client_->notify("textDocument/didSave", QJsonObject{{"textDocument", documentId()}});
    }
}

bool LinterLsp::isReady() const {
    return client_ != nullptr && client_->isReady() && opened_;
}

QJsonObject LinterLsp::documentId() const {
    return {{"uri", pathToUri(openedPath_)}};
}

void LinterLsp::attach(LspClient* client) {
    if (client_) {
        client_->disconnect(this);
    }
    client_ = client;
    opened_ = false;
    if (!client) {
        return;
    }
    if (client->isReady()) {
        openDocument();
    } else {
        connect(client, &LspClient::ready, this, &LinterLsp::openDocument, Qt::SingleShotConnection);
    }
    connect(client, &LspClient::stopped, this, [this] { opened_ = false; });
}

void LinterLsp::openDocument() {
    if (client_ == nullptr || editor_->filePath().isEmpty()) {
        return;
    }
    openedPath_ = editor_->filePath();
    version_ = 1;
    client_->notify("textDocument/didOpen",
                    QJsonObject{{"textDocument", QJsonObject{{"uri", pathToUri(openedPath_)},
                                                             {"languageId", editor_->languageId()},
                                                             {"version", version_},
                                                             {"text", editor_->currentText()}}}});
    opened_ = true;
}

void LinterLsp::closeDocument() {
    if (opened_ && client_ != nullptr) {
        client_->notify("textDocument/didClose", QJsonObject{{"textDocument", documentId()}});
    }
    opened_ = false;
}

void LinterLsp::onChanged(const DocumentChange& change) {
    if (!opened_ || client_ == nullptr) {
        return;
    }
    if (client_->syncKind() != LspClient::SyncKind::Incremental) {
        sendFullText();
        return;
    }
    const LspRange range{{change.start.row, change.start.column}, {change.oldEnd.row, change.oldEnd.column}};
    client_->notify("textDocument/didChange",
                    QJsonObject{{"textDocument", QJsonObject{{"uri", pathToUri(openedPath_)}, {"version", ++version_}}},
                                {"contentChanges", QJsonArray{QJsonObject{{"range", toJson(range)}, {"text", change.insertedText}}}}});
}

void LinterLsp::sendFullText() {
    if (!opened_ || client_ == nullptr) {
        return;
    }
    client_->notify("textDocument/didChange",
                    QJsonObject{{"textDocument", QJsonObject{{"uri", pathToUri(openedPath_)}, {"version", ++version_}}},
                                {"contentChanges", QJsonArray{QJsonObject{{"text", editor_->currentText()}}}}});
}

void LinterLsp::requestCodeActions(const LspRange& range, const QJsonArray& diagnostics,
                                   std::function<void(const QList<CodeActionEntry>&)> handler) {
    if (!isReady() || !client_->supports("codeActionProvider")) {
        handler({});
        return;
    }
    const QJsonObject params{{"textDocument", documentId()},
                             {"range", toJson(range)},
                             {"context", QJsonObject{{"diagnostics", diagnostics}, {"triggerKind", kTriggerInvoked}}}};
    client_->request("textDocument/codeAction", params, this,
                     [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
                         handler(error.isEmpty() ? parseCodeActions(result) : QList<CodeActionEntry>());
                     });
}

void LinterLsp::applyCodeAction(const CodeActionEntry& action) {
    if (client_ == nullptr) {
        return;
    }
    const bool canResolve = client_->capabilities().value("codeActionProvider").toObject().value("resolveProvider").toBool();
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
        client_->request("workspace/executeCommand",
                         QJsonObject{{"command", action.command.value("command")}, {"arguments", action.command.value("arguments")}},
                         this, {});
    }
}

void LinterLsp::requestOrganizeImports(std::function<void(const QHash<QString, QList<LspTextEdit>>&)> handler) {
    if (!isReady() || !client_->supports("codeActionProvider")) {
        handler({});
        return;
    }
    const LspPosition end = editor_->lspPosition(editor_->document()->characterCount() - 1);
    const QJsonObject params{{"textDocument", documentId()},
                             {"range", toJson(LspRange{{0, 0}, end})},
                             {"context", QJsonObject{{"diagnostics", QJsonArray()}, {"only", QJsonArray{"source.organizeImports"}}}}};
    client_->request("textDocument/codeAction", params, this,
                     [this, handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
                         const QList<CodeActionEntry> actions = error.isEmpty() ? parseCodeActions(result) : QList<CodeActionEntry>();
                         for (const CodeActionEntry& action : actions) {
                             if (action.kind.startsWith(QStringLiteral("source.organizeImports"))) {
                                 resolveEdit(action, handler);
                                 return;
                             }
                         }
                         handler({});
                     });
}

void LinterLsp::resolveEdit(const CodeActionEntry& action,
                            const std::function<void(const QHash<QString, QList<LspTextEdit>>&)>& handler) {
    // ruff 先只給動作，選了才用 codeAction/resolve 補上編輯 / ruff sends the action first and the edit on resolve.
    if (action.hasEdit || client_ == nullptr) {
        handler(action.edit);
        return;
    }
    client_->request("codeAction/resolve", action.raw, this, [handler](const QJsonValue& result, const QJsonObject& error) {
        handler(error.isEmpty() ? parseCodeAction(result.toObject()).edit : QHash<QString, QList<LspTextEdit>>());
    });
}

}  // namespace je
