#include "ui/LinterLsp.h"

#include "core/ExtraLanguageServers.h"
#include "core/LspClient.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/LspManager.h"

#include <QJsonArray>

#include <algorithm>
#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kTriggerInvoked = 1;
constexpr char kCodeActionProvider[] = "codeActionProvider";

using EditHandler = std::function<void(const QHash<QString, QList<LspTextEdit>>&)>;

// 多個伺服器同時回答程式碼動作：全部回來才交出，順序固定為附加伺服器的順序
// Several servers answer code actions at once: the answer is handed over once all are in, in the servers' order.
struct ActionGather {
    QList<std::pair<QString, QList<CodeActionEntry>>> answers;
    qsizetype pending = 0;
    std::function<void(const QList<CodeActionEntry>&)> handler;
};

}  // namespace

LinterLsp::LinterLsp(CodeEditor* editor, LspManager* manager) : QObject(editor), editor_(editor), manager_(manager) {
    connect(editor_->mirror(), &DocumentMirror::changed, this, &LinterLsp::onChanged);
    connect(editor_->mirror(), &DocumentMirror::reset, this, qOverload<>(&LinterLsp::sendFullText));
    connect(editor_, &CodeEditor::saved, this, &LinterLsp::onSaved);
    // 專案樹裡改名和另存新檔一樣，主要伺服器也這樣處理；否則 ruff 會留著舊路徑
    // A rename in the project tree is a Save As, as the primary server treats it; otherwise ruff keeps the old URI.
    connect(editor_, &CodeEditor::pathChanged, this, &LinterLsp::onSaved);
    connect(manager_, &LspManager::linterStarted, this, [this](const QString& languageId, LspClient*) {
        if (languageId == editor_->languageId()) {
            sync();
        }
    });
    manager_->discoverExtraServers(editor_->languageId());
    sync();
}

LinterLsp::~LinterLsp() {
    closeDocuments();
}

// 跟上 LspManager 目前的附加伺服器：停掉的放掉，新的開啟文件
// Follow LspManager's current additional servers: drop the stopped ones and open the document on new ones.
void LinterLsp::sync() {
    const QList<LspManager::ExtraServer> servers = manager_->extraServers(editor_->languageId());
    attachments_.removeIf([&servers](const Attachment& attachment) {
        return attachment.client == nullptr
               || std::none_of(servers.cbegin(), servers.cend(),
                               [&attachment](const LspManager::ExtraServer& server) { return server.client == attachment.client; });
    });
    for (const LspManager::ExtraServer& server : servers) {
        if (find(server.client) == nullptr) {
            attach(server.id, server.client, server.formatting);
        }
    }
}

void LinterLsp::attach(const QString& id, LspClient* client, bool formatting) {
    Attachment entry;
    entry.id = id;
    entry.client = client;
    entry.formatting = formatting;
    attachments_.append(entry);
    connect(client, &LspClient::stopped, this, [this, client] {
        if (Attachment* attachment = find(client)) {
            attachment->opened = false;
        }
    });
    if (client->isReady()) {
        openDocument(attachments_.last());
        return;
    }
    connect(client, &LspClient::ready, this, [this, client] {
        if (Attachment* attachment = find(client)) {
            openDocument(*attachment);
        }
    }, Qt::SingleShotConnection);
}

LinterLsp::Attachment* LinterLsp::find(const LspClient* client) {
    for (Attachment& attachment : attachments_) {
        if (attachment.client == client) {
            return &attachment;
        }
    }
    return nullptr;
}

const LinterLsp::Attachment* LinterLsp::findById(const QString& id) const {
    for (const Attachment& attachment : attachments_) {
        if (attachment.id == id) {
            return &attachment;
        }
    }
    return attachments_.isEmpty() || !id.isEmpty() ? nullptr : &attachments_.constFirst();
}

void LinterLsp::onSaved(const QString& path) {
    if (pathKey(path) != pathKey(openedPath_)) {
        // 另存新檔：每個伺服器都關掉舊檔、開新檔 / Save As: every server closes the old document and opens the new one.
        closeDocuments();
        for (const Attachment& attachment : std::as_const(attachments_)) {
            if (attachment.client != nullptr) {
                attachment.client->disconnect(this);
            }
        }
        attachments_.clear();
        manager_->discoverExtraServers(editor_->languageId());
        sync();
        return;
    }
    for (const Attachment& attachment : std::as_const(attachments_)) {
        if (attachment.opened && attachment.client != nullptr) {
            attachment.client->notify("textDocument/didSave", QJsonObject{{"textDocument", documentId()}});
        }
    }
}

bool LinterLsp::readyFor(const Attachment& attachment, const QString& provider) const {
    return attachment.client != nullptr && attachment.client->isReady() && attachment.opened
           && (provider.isEmpty() || attachment.client->supports(provider));
}

bool LinterLsp::isReady() const {
    return std::any_of(attachments_.cbegin(), attachments_.cend(),
                       [this](const Attachment& attachment) { return readyFor(attachment, QString()); });
}

QList<QPointer<LspClient>> LinterLsp::clientsWith(const QString& provider) const {
    QList<QPointer<LspClient>> clients;
    for (const Attachment& attachment : attachments_) {
        if (readyFor(attachment, provider)) {
            clients.append(attachment.client);
        }
    }
    return clients;
}

LspClient* LinterLsp::formattingClient() const {
    for (const Attachment& attachment : attachments_) {
        if (attachment.formatting && readyFor(attachment, QStringLiteral("documentFormattingProvider"))) {
            return attachment.client;
        }
    }
    return nullptr;
}

QJsonObject LinterLsp::documentId() const {
    return {{"uri", pathToUri(openedPath_)}};
}

void LinterLsp::openDocument(Attachment& attachment) {
    if (attachment.client == nullptr || editor_->filePath().isEmpty()) {
        return;
    }
    openedPath_ = editor_->filePath();
    attachment.version = attachment.client->nextDocumentVersion(openedPath_);
    attachment.client->notify("textDocument/didOpen",
                              QJsonObject{{"textDocument", QJsonObject{{"uri", pathToUri(openedPath_)},
                                                                       {"languageId", editor_->languageId()},
                                                                       {"version", attachment.version},
                                                                       {"text", editor_->currentText()}}}});
    attachment.opened = true;
}

void LinterLsp::closeDocuments() {
    for (Attachment& attachment : attachments_) {
        if (attachment.opened && attachment.client != nullptr) {
            attachment.client->notify("textDocument/didClose", QJsonObject{{"textDocument", documentId()}});
        }
        attachment.opened = false;
    }
}

void LinterLsp::onChanged(const DocumentChange& change) {
    const LspRange range{{change.start.row, change.start.column}, {change.oldEnd.row, change.oldEnd.column}};
    for (Attachment& attachment : attachments_) {
        if (!attachment.opened || attachment.client == nullptr) {
            continue;
        }
        if (attachment.client->syncKind() != LspClient::SyncKind::Incremental) {
            sendFullText(attachment);
            continue;
        }
        attachment.client->notify(
            "textDocument/didChange",
            QJsonObject{{"textDocument", QJsonObject{{"uri", pathToUri(openedPath_)}, {"version", ++attachment.version}}},
                        {"contentChanges", QJsonArray{QJsonObject{{"range", toJson(range)}, {"text", change.insertedText}}}}});
    }
}

void LinterLsp::sendFullText() {
    for (Attachment& attachment : attachments_) {
        sendFullText(attachment);
    }
}

void LinterLsp::sendFullText(Attachment& attachment) {
    if (!attachment.opened || attachment.client == nullptr) {
        return;
    }
    attachment.client->notify(
        "textDocument/didChange",
        QJsonObject{{"textDocument", QJsonObject{{"uri", pathToUri(openedPath_)}, {"version", ++attachment.version}}},
                    {"contentChanges", QJsonArray{QJsonObject{{"text", editor_->currentText()}}}}});
}

int LinterLsp::resendText(const LspClient* client) {
    for (Attachment& attachment : attachments_) {
        if (attachment.client == client && attachment.opened) {
            sendFullText(attachment);
            return attachment.version;
        }
    }
    return 0;
}

void LinterLsp::requestCodeActions(const LspRange& range, const QJsonArray& diagnostics,
                                   std::function<void(const QList<CodeActionEntry>&)> handler) {
    auto gather = std::make_shared<ActionGather>();
    gather->handler = std::move(handler);
    for (const Attachment& attachment : std::as_const(attachments_)) {
        if (readyFor(attachment, QLatin1StringView(kCodeActionProvider))) {
            gather->answers.append({attachment.id, {}});
        }
    }
    gather->pending = gather->answers.size();
    if (gather->pending == 0) {
        gather->handler({});
        return;
    }
    const QJsonObject params{{"textDocument", documentId()},
                             {"range", toJson(range)},
                             {"context", QJsonObject{{"diagnostics", diagnostics}, {"triggerKind", kTriggerInvoked}}}};
    for (qsizetype i = 0; i < gather->answers.size(); ++i) {
        const Attachment* attachment = findById(gather->answers.at(i).first);
        // 情境物件是 this：編輯器關閉後不會再收到回覆 / The context is this, so a closed editor never gets the answer.
        attachment->client->request("textDocument/codeAction", params, this,
                                    [gather, i](const QJsonValue& result, const QJsonObject& error) {
                                        gather->answers[i].second = error.isEmpty() ? parseCodeActions(result) : QList<CodeActionEntry>();
                                        if (--gather->pending == 0) {
                                            gather->handler(concatCodeActions({}, gather->answers));
                                        }
                                    });
    }
}

void LinterLsp::applyCodeAction(const CodeActionEntry& action) {
    const Attachment* attachment = findById(action.serverId);
    LspClient* client = attachment != nullptr ? attachment->client.data() : nullptr;
    if (client == nullptr) {
        return;
    }
    const bool canResolve = client->capabilities().value(QLatin1StringView(kCodeActionProvider)).toObject().value("resolveProvider").toBool();
    if (!action.hasEdit && action.command.isEmpty() && canResolve) {
        client->request("codeAction/resolve", action.raw, this, [this, serverId = action.serverId](const QJsonValue& result, const QJsonObject& error) {
            CodeActionEntry resolved = parseCodeAction(result.toObject());
            resolved.fromLinter = true;
            resolved.serverId = serverId;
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
        client->request("workspace/executeCommand",
                        QJsonObject{{"command", action.command.value("command")}, {"arguments", action.command.value("arguments")}},
                        this, {});
    }
}

void LinterLsp::requestOrganizeImports(EditHandler handler) {
    organizeFrom(0, std::move(handler));
}

// 依序問每個伺服器，第一個給得出整理 import 的就用它 / Ask each server in turn and use the first that organises imports.
void LinterLsp::organizeFrom(qsizetype index, EditHandler handler) {
    while (index < attachments_.size() && !readyFor(attachments_.at(index), QLatin1StringView(kCodeActionProvider))) {
        ++index;
    }
    if (index >= attachments_.size()) {
        handler({});
        return;
    }
    LspClient* client = attachments_.at(index).client;
    const LspPosition end = editor_->lspPosition(editor_->document()->characterCount() - 1);
    const QJsonObject params{{"textDocument", documentId()},
                             {"range", toJson(LspRange{{0, 0}, end})},
                             {"context", QJsonObject{{"diagnostics", QJsonArray()}, {"only", QJsonArray{"source.organizeImports"}}}}};
    client->request("textDocument/codeAction", params, this,
                    [this, index, client = QPointer(client), handler = std::move(handler)](const QJsonValue& result,
                                                                                           const QJsonObject& error) {
                        const QList<CodeActionEntry> actions = error.isEmpty() ? parseCodeActions(result) : QList<CodeActionEntry>();
                        for (const CodeActionEntry& action : actions) {
                            if (action.kind.startsWith(QStringLiteral("source.organizeImports"))) {
                                resolveEdit(client, action, handler);
                                return;
                            }
                        }
                        organizeFrom(index + 1, handler);
                    });
}

void LinterLsp::resolveEdit(LspClient* client, const CodeActionEntry& action, const EditHandler& handler) {
    // ruff 先只給動作，選了才用 codeAction/resolve 補上編輯 / ruff sends the action first and the edit on resolve.
    if (action.hasEdit || client == nullptr) {
        handler(action.edit);
        return;
    }
    client->request("codeAction/resolve", action.raw, this, [handler](const QJsonValue& result, const QJsonObject& error) {
        handler(error.isEmpty() ? parseCodeAction(result.toObject()).edit : QHash<QString, QList<LspTextEdit>>());
    });
}

}  // namespace je
