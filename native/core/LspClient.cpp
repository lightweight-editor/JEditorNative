#include "core/LspClient.h"

#include "core/LspTypes.h"
#include "core/RpcProcess.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMetaMethod>
#include <QtConcurrentRun>
#include <QPointer>

#include <memory>
#include <utility>

namespace je {

namespace {

constexpr auto kFoldersChanged = "workspace/didChangeWorkspaceFolders";
constexpr auto kFilesChanged = "workspace/didChangeWatchedFiles";
constexpr int kShutdownTimeoutMs = 2000;
constexpr int kMethodNotFound = -32601;
constexpr int kRequestCancelled = -32800;

QJsonArray folderEntries(const QString& root, const QStringList& folders) {
    QJsonArray entries;
    QSet<QString> seen;
    const auto append = [&](const QString& path) {
        const QString key = pathKey(path);
        if (!key.isEmpty() && !seen.contains(key)) {
            seen.insert(key);
            const auto name = QFileInfo(path).fileName();
            entries.append(QJsonObject{{"uri", pathToUri(path)}, {"name", name.isEmpty() ? path : name}});
        }
    };
    append(root);
    for (const auto& folder : folders) {
        append(folder);
    }
    return entries;
}

QJsonArray difference(const QJsonArray& folders, const QJsonArray& other) {
    QJsonArray delta;
    for (const auto& folder : folders) {
        if (!other.contains(folder)) {
            delta.append(folder);
        }
    }
    return delta;
}

QJsonObject errorObject(int code, const QString& message) {
    return {{"code", code}, {"message", message}};
}

}  // namespace

LspClient::LspClient(QObject* parent) : QObject(parent) {}

LspClient::~LspClient() {
    if (!isRunning() || shutdown_ == Shutdown::Exiting) {
        return;
    }
    // 等不到回覆也讓背景通道把最後的訊息送完，然後自行關閉。
    // Leave final writes and the shutdown deadline to the channel when the client goes away.
    if (shutdown_ == Shutdown::None || !ready_) {
        process_->write({{"jsonrpc", "2.0"}, {"id", nextId_++}, {"method", "shutdown"}});
    }
    process_->write({{"jsonrpc", "2.0"}, {"method", "exit"}});
}

bool LspClient::start(const QStringList& command, const QString& rootPath, const QStringList& workspaceFolders,
                      const QProcessEnvironment& environment) {
    if (command.isEmpty() || command.first().trimmed().isEmpty() || process_ != nullptr) {
        return false;
    }
    openDocuments_.clear();
    documentVersions_.clear();
    rootPath_ = rootPath;
    workspaceFolders_ = folderEntries(rootPath_, workspaceFolders);
    folderSubscriptions_.clear();
    serverName_ = QFileInfo(command.first()).completeBaseName();
    shutdown_ = Shutdown::None;
    process_ = new RpcProcess({RpcProcess::Peer::LanguageServer, command, rootPath, environment}, this);
    connect(process_, &RpcProcess::message, this, &LspClient::processMessage);
    connect(process_, &RpcProcess::logMessage, this, &LspClient::logMessage);
    connect(process_, &RpcProcess::exited, this, [this](int, bool crashed) { onExited(crashed); });
    const int id = nextId_++;
    pending_.insert(id, [this](const QJsonValue& result, const QJsonObject& error) {
        if (!error.isEmpty()) {
            if (isRunning()) {
                process_->killAfter(0);
                emit logMessage(QStringLiteral("initialize failed: %1").arg(error.value("message").toString()));
            }
            return;
        }
        onInitialized(result);
    });
    sendNow({{"jsonrpc", "2.0"}, {"id", id}, {"method", "initialize"}, {"params", initializeParams()}});
    return true;
}

void LspClient::onExited(bool crashed) {
    const bool unexpected = shutdown_ == Shutdown::None || crashed;
    ready_ = false;
    capabilities_ = {};
    queued_.clear();
    lent_.clear();
    const QPointer<LspClient> guard(this);
    const auto handlers = std::exchange(pending_, {});
    for (const ResponseHandler& handler : handlers) {
        handler(QJsonValue(), errorObject(kRequestCancelled, "server stopped"));
        if (!guard) {
            return;
        }
    }
    process_->deleteLater();
    process_ = nullptr;
    emit stopped(unexpected);
}

void LspClient::stop() {
    if (!isRunning() || shutdown_ != Shutdown::None) {
        return;
    }
    shutdown_ = Shutdown::Requested;
    queued_.clear();
    process_->killAfter(kShutdownTimeoutMs);
    request("shutdown", QJsonValue(), this, [this](const QJsonValue&, const QJsonObject&) {
        if (isRunning()) {
            shutdown_ = Shutdown::Exiting;
            sendNow({{"jsonrpc", "2.0"}, {"method", "exit"}});
        }
    });
}

bool LspClient::isRunning() const {
    return process_ != nullptr && process_->isRunning();
}

namespace {

QJsonObject semanticTokenCapabilities() {
    return {{"requests", QJsonObject{{"range", true}, {"full", true}}},
            {"tokenTypes", QJsonArray{"namespace", "type", "class", "enum", "interface", "struct", "typeParameter", "parameter",
                                      "variable", "property", "enumMember", "function", "method", "decorator"}},
            {"tokenModifiers", QJsonArray{"declaration", "definition", "readonly", "static", "defaultLibrary"}},
            {"formats", QJsonArray{"relative"}},
            {"overlappingTokenSupport", false},
            {"multilineTokenSupport", false},
            // 只用來補上語法猜不準的名稱 / Only used to correct names that syntax has to guess.
            {"augmentsSyntaxTokens", true}};
}

}  // namespace

QJsonObject LspClient::initializeParams() const {
    const QJsonObject textDocument{
        {"synchronization", QJsonObject{{"didSave", true}, {"dynamicRegistration", false}}},
        {"completion",
         QJsonObject{{"completionItem", QJsonObject{{"snippetSupport", false},
                                                    {"labelDetailsSupport", true},
                                                    {"resolveSupport", QJsonObject{{"properties", QJsonArray{"additionalTextEdits"}}}},
                                                    {"documentationFormat", QJsonArray{"plaintext", "markdown"}}}},
                     {"contextSupport", true}}},
        {"hover", QJsonObject{{"contentFormat", QJsonArray{"plaintext", "markdown"}}}},
        {"definition", QJsonObject{{"linkSupport", true}}},
        {"references", QJsonObject{}},
        {"rename", QJsonObject{{"prepareSupport", false}}},
        {"formatting", QJsonObject{}},
        {"documentSymbol", QJsonObject{{"hierarchicalDocumentSymbolSupport", true}}},
        {"codeAction",
         QJsonObject{{"codeActionLiteralSupport",
                      QJsonObject{{"codeActionKind",
                                   QJsonObject{{"valueSet", QJsonArray{"", "quickfix", "refactor", "refactor.extract",
                                                                       "refactor.inline", "refactor.rewrite", "source",
                                                                       "source.organizeImports"}}}}}},
                     {"isPreferredSupport", true},
                     {"resolveSupport", QJsonObject{{"properties", QJsonArray{"edit"}}}}}},
        {"signatureHelp",
         QJsonObject{{"signatureInformation",
                      QJsonObject{{"documentationFormat", QJsonArray{"plaintext", "markdown"}},
                                  {"parameterInformation", QJsonObject{{"labelOffsetSupport", true}}},
                                  {"activeParameterSupport", true}}},
                     {"contextSupport", true}}},
        {"foldingRange", QJsonObject{{"lineFoldingOnly", true}}},
        {"publishDiagnostics", QJsonObject{{"relatedInformation", false}, {"versionSupport", true}}},
        {"semanticTokens", semanticTokenCapabilities()},
    };
    const QJsonObject workspace{
        {"workspaceFolders", true},
        {"configuration", true},
        {"applyEdit", true},
        {"workspaceEdit", QJsonObject{{"documentChanges", true}}},
        {"executeCommand", QJsonObject{}},
        {"didChangeWatchedFiles", QJsonObject{{"dynamicRegistration", true}, {"relativePatternSupport", false}}},
    };
    const QString rootUri = pathToUri(rootPath_);
    return {
        {"processId", static_cast<qint64>(QCoreApplication::applicationPid())},
        {"clientInfo", QJsonObject{{"name", "JEditorNative"}}},
        {"rootUri", rootUri},
        {"rootPath", rootPath_},
        {"workspaceFolders", workspaceFolders_},
        {"capabilities", QJsonObject{{"textDocument", textDocument},
                                     {"workspace", workspace},
                                     {"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}}}},
    };
}

void LspClient::onInitialized(const QJsonValue& result) {
    capabilities_ = result.toObject().value("capabilities").toObject();
    const auto name = result.toObject().value("serverInfo").toObject().value("name").toString().simplified();
    if (!name.isEmpty()) {
        constexpr int kNameLimit = 128;
        serverName_ = name.left(kNameLimit);
    }
    const auto workspace = capabilities_.value("workspace").toObject();
    const auto changes = workspace.value("workspaceFolders").toObject().value("changeNotifications");
    if (changes.isString() || changes.toBool()) {
        folderSubscriptions_.insert(changes.toString());
    }
    sendNow({{"jsonrpc", "2.0"}, {"method", "initialized"}, {"params", QJsonObject{}}});
    ready_ = true;
    const QList<QJsonObject> queued = std::exchange(queued_, {});
    for (const QJsonObject& message : queued) {
        sendNow(message);
    }
    if (shutdown_ == Shutdown::None) {
        emit ready();
    }
}

bool LspClient::setWorkspaceFolders(const QStringList& folders) {
    const auto next = folderEntries(rootPath_, folders);
    if (next == workspaceFolders_) {
        return true;
    }
    if (!ready_ || shutdown_ != Shutdown::None || folderSubscriptions_.isEmpty()) {
        return false;
    }
    const auto previous = std::exchange(workspaceFolders_, next);
    const auto added = difference(next, previous);
    const auto removed = difference(previous, next);
    if (!added.isEmpty() || !removed.isEmpty()) {
        notify(QLatin1StringView(kFoldersChanged),
               QJsonObject{{"event", QJsonObject{{"added", added}, {"removed", removed}}}});
    }
    return true;
}

void LspClient::reportFileChanges(const QJsonArray& events) {
    if (ready_ && shutdown_ == Shutdown::None && !events.isEmpty() && !fileSubscriptions_.isEmpty()) {
        notify(QLatin1StringView(kFilesChanged), QJsonObject{{"changes", events}});
    }
}

void LspClient::updateRegistrations(const QJsonObject& params, bool add) {
    // LSP 3.17 的取消註冊欄位拼成 unregisterations，也接受修正後的拼法。
    // LSP 3.17 spells the field unregisterations. Accept the corrected spelling too.
    const auto unregister = params.contains("unregisterations") ? "unregisterations" : "unregistrations";
    const auto registrations = params.value(add ? "registrations" : unregister).toArray();
    for (const auto& value : registrations) {
        const auto entry = value.toObject();
        const auto id = entry.value("id").toString();
        const auto method = entry.value("method").toString();
        auto* subscriptions = method == QLatin1StringView(kFoldersChanged) ? &folderSubscriptions_
                              : method == QLatin1StringView(kFilesChanged) ? &fileSubscriptions_
                                                                           : nullptr;
        if (id.isEmpty() || subscriptions == nullptr) {
            continue;
        }
        if (add) {
            subscriptions->insert(id);
        } else {
            subscriptions->remove(id);
        }
    }
}

int LspClient::request(const QString& method, const QJsonValue& params, QObject* context, ResponseHandler handler) {
    const int id = nextId_++;
    // 回應到達時 context 已經不在（例如分頁關了），就不呼叫處理函式
    // When the context is gone by the time the answer arrives (a closed tab, say), the handler is not called.
    const QPointer<QObject> guard(context);
    pending_.insert(id, [guard, handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
        if (guard != nullptr && handler) {
            handler(result, error);
        }
    });
    QJsonObject message{{"jsonrpc", "2.0"}, {"id", id}, {"method", method}};
    if (!params.isUndefined() && !params.isNull()) {
        message.insert("params", params);
    }
    send(message);
    return id;
}

int LspClient::lend(const QString& path, const QString& languageId, const QString& text) {
    const QString uri = pathToUri(path);
    const QString key = pathKey(path);
    if (const auto lent = lent_.find(key); lent != lent_.end()) {
        // 另一個查詢也在用；內容可能又變了 / Another query uses it too; the content may have changed again.
        ++lent->users;
        documentVersions_.insert(key, ++lent->version);
        send({{"jsonrpc", "2.0"}, {"method", "textDocument/didChange"},
              {"params", QJsonObject{{"textDocument", QJsonObject{{"uri", uri}, {"version", lent->version}}},
                                     {"contentChanges", QJsonArray{QJsonObject{{"text", text}}}}}}});
        return lent->version;
    }
    if (openDocuments_.contains(key)) {
        return 0;
    }
    const int version = nextDocumentVersion(path);
    notify("textDocument/didOpen", QJsonObject{{"textDocument", QJsonObject{{"uri", uri}, {"languageId", languageId},
                                                                          {"version", version}, {"text", text}}}});
    lent_.insert(key, {1, version});
    return version;
}

void LspClient::giveBack(const QString& path) {
    const auto lent = lent_.find(pathKey(path));
    if (lent != lent_.end() && --lent->users == 0) {
        // 借用期間的結果沒有收下，先前記下的問題仍然有效，所以不發 documentClosed
        // Results that came while it was lent were not taken, so the problems known before still hold and documentClosed is not emitted.
        openDocuments_.remove(lent.key());
        lent_.erase(lent);
        notify("textDocument/didClose", QJsonObject{{"textDocument", QJsonObject{{"uri", pathToUri(path)}}}});
    }
}

int LspClient::nextDocumentVersion(const QString& path) const {
    return documentVersions_.value(pathKey(path)) + 1;
}

bool LspClient::acceptsDiagnostics(const QString& path, int version) const {
    const QString key = pathKey(path);
    return version < 0 || (openDocuments_.contains(key) && version == documentVersions_.value(key));
}

void LspClient::notify(const QString& method, const QJsonValue& params) {
    const QString uri = params.toObject().value("textDocument").toObject().value("uri").toString();
    const QString key = uri.isEmpty() ? QString() : pathKey(uriToPath(uri));
    if (method == "textDocument/didOpen" && lent_.remove(key)) {
        send({{"jsonrpc", "2.0"}, {"method", "textDocument/didClose"}, {"params", QJsonObject{{"textDocument", QJsonObject{{"uri", uri}}}}}});
    }
    if (method == "textDocument/didOpen" || method == "textDocument/didChange") {
        const int version = params.toObject().value("textDocument").toObject().value("version").toInt();
        documentVersions_.insert(key, version);
    }
    send({{"jsonrpc", "2.0"}, {"method", method}, {"params", params}});
    if (method == "textDocument/didOpen") {
        openDocuments_.insert(key);
    } else if (method == "textDocument/didClose" && openDocuments_.remove(key)) {
        emit documentClosed(uriToPath(uri));
    }
}

void LspClient::cancelRequest(int id) {
    if (!pending_.remove(id)) {
        return;
    }
    if (ready_) {
        notify("$/cancelRequest", QJsonObject{{"id", id}});
    } else {
        queued_.removeIf([id](const QJsonObject& message) { return message.value("id").toInt() == id; });
    }
}

bool LspClient::supports(const QString& provider) const {
    const QJsonValue value = capabilities_.value(provider);
    return value.isObject() || (value.isBool() && value.toBool());
}

LspClient::SyncKind LspClient::syncKind() const {
    const QJsonValue sync = capabilities_.value("textDocumentSync");
    const int kind = sync.isObject() ? sync.toObject().value("change").toInt() : sync.toInt();
    if (kind == static_cast<int>(SyncKind::Incremental)) {
        return SyncKind::Incremental;
    }
    return kind == static_cast<int>(SyncKind::Full) ? SyncKind::Full : SyncKind::None;
}

QStringList LspClient::signatureTriggers() const {
    QStringList triggers;
    const QJsonObject provider = capabilities_.value("signatureHelpProvider").toObject();
    for (const char* key : {"triggerCharacters", "retriggerCharacters"}) {
        for (const QJsonValue& value : provider.value(QLatin1StringView(key)).toArray()) {
            triggers.append(value.toString());
        }
    }
    triggers.removeDuplicates();
    return triggers;
}

bool LspClient::resolvesCompletions() const {
    return capabilities_.value("completionProvider").toObject().value("resolveProvider").toBool();
}

QStringList LspClient::completionTriggers() const {
    QStringList triggers;
    for (const QJsonValue& value : capabilities_.value("completionProvider").toObject().value("triggerCharacters").toArray()) {
        triggers.append(value.toString());
    }
    return triggers;
}

void LspClient::send(const QJsonObject& message) {
    if (!ready_) {
        queued_.append(message);
        return;
    }
    sendNow(message);
}

void LspClient::sendNow(const QJsonObject& message) {
    if (process_ != nullptr) {
        process_->write(message);
    }
    emit messageSent(message);
}

void LspClient::processMessage(const QJsonObject& message) {
    handleMessage(message);
}

void LspClient::handleMessage(const QJsonObject& message) {
    const bool hasId = message.contains("id");
    const bool hasMethod = message.contains("method");
    if (hasId && hasMethod) {
        handleServerRequest(message);
    } else if (hasMethod) {
        handleNotification(message);
    } else if (hasId) {
        const int id = message.value("id").toInt();
        const ResponseHandler handler = pending_.take(id);
        if (handler) {
            handler(message.value("result"), message.value("error").toObject());
        }
    }
}

void LspClient::handleServerRequest(const QJsonObject& message) {
    const QString method = message.value("method").toString();
    QJsonObject reply{{"jsonrpc", "2.0"}, {"id", message.value("id")}};
    if (method == "workspace/configuration") {
        // 沒有設定的區段回 null，伺服器用它自己的預設值 / A section without settings gets null, so the server uses its defaults.
        QJsonArray items;
        const QJsonArray asked = message.value("params").toObject().value("items").toArray();
        for (const QJsonValue& item : asked) {
            const QJsonValue value = configuration_.value(item.toObject().value("section").toString());
            items.append(value.isUndefined() ? QJsonValue(QJsonValue::Null) : value);
        }
        reply.insert("result", items);
    } else if (method == "workspace/applyEdit") {
        // 伺服器在實際寫入結束後才收到回覆。重啟後不可將舊結果送給新程序。
        // Acknowledge after writes finish. Replies must never cross a server restart.
        const auto complete = [client = QPointer<LspClient>(this), peer = QPointer<RpcProcess>(process_),
                               hadPeer = process_ != nullptr, answered = std::make_shared<bool>(false), reply](bool applied) mutable {
            if (!client || (hadPeer && !peer) || client->process_ != peer || std::exchange(*answered, true)) {
                return;
            }
            reply.insert("result", QJsonObject{{"applied", applied}});
            client->sendNow(reply);
        };
        if (isSignalConnected(QMetaMethod::fromSignal(&LspClient::workspaceEditRequested))) {
            auto* watcher = new QFutureWatcher<WorkspaceEdits>(this);
            connect(watcher, &QFutureWatcherBase::finished, this,
                    [this, watcher, peer = QPointer<RpcProcess>(process_), hadPeer = process_ != nullptr,
                     done = WorkspaceEditReply(complete)] {
                watcher->deleteLater();
                if ((hadPeer && !peer) || process_ != peer) {
                    return;
                }
                const auto edits = watcher->result();
                if (edits.isEmpty()) {
                    done(false);
                } else {
                    emit workspaceEditRequested(edits, done);
                }
            });
            watcher->setFuture(QtConcurrent::run(checkedWorkspaceEdit, message.value("params").toObject().value("edit")));
            return;
        }
        reply.insert("result", QJsonObject{{"applied", false}});
    } else if (method == "workspace/workspaceFolders") {
        reply.insert("result", workspaceFolders_);
    } else if (method == "client/registerCapability" || method == "client/unregisterCapability") {
        updateRegistrations(message.value("params").toObject(), method == "client/registerCapability");
        reply.insert("result", QJsonValue::Null);
    } else if (method == "window/workDoneProgress/create" || method == "window/showMessageRequest") {
        reply.insert("result", QJsonValue::Null);
    } else {
        reply.insert("error", errorObject(kMethodNotFound, QStringLiteral("%1 is not supported").arg(method)));
    }
    sendNow(reply);
}

void LspClient::handleNotification(const QJsonObject& message) {
    const QString method = message.value("method").toString();
    const QJsonObject params = message.value("params").toObject();
    if (method == "textDocument/publishDiagnostics") {
        emit diagnosticsPublished(uriToPath(params.value("uri").toString()), params.value("diagnostics").toArray(), params.value("version").toInt(-1));
    } else if (method == "$/progress") {
        emit partialResult(params.value("token"), params.value("value"));
    } else if (method == "window/logMessage" || method == "window/showMessage") {
        emit logMessage(params.value("message").toString());
    }
}

}  // namespace je
