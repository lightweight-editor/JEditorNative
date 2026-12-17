#include "core/LspClient.h"

#include "core/LspTypes.h"
#include "core/PluginCommands.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMetaMethod>
#include <QPointer>
#include <QTimer>

#include <utility>

namespace je {

namespace {

constexpr int kShutdownTimeoutMs = 2000;
constexpr int kKillWaitMs = 500;
constexpr int kMethodNotFound = -32601;
constexpr int kRequestCancelled = -32800;

QJsonObject errorObject(int code, const QString& message) {
    return {{"code", code}, {"message", message}};
}

}  // namespace

LspClient::LspClient(QObject* parent) : QObject(parent) {}

LspClient::~LspClient() {
    if (process_ != nullptr && process_->state() != QProcess::NotRunning) {
        // 物件要消失了：盡量依協定道別，然後不再等待
        // Going away: say goodbye by the protocol if possible, then stop waiting.
        process_->disconnect(this);
        sendNow({{"jsonrpc", "2.0"}, {"id", nextId_++}, {"method", "shutdown"}});
        sendNow({{"jsonrpc", "2.0"}, {"method", "exit"}});
        process_->closeWriteChannel();
        if (!process_->waitForFinished(kKillWaitMs)) {
            process_->kill();
            process_->waitForFinished(kKillWaitMs);
        }
    }
}

bool LspClient::start(const QStringList& command, const QString& rootPath) {
    if (command.isEmpty() || isRunning()) {
        return false;
    }
    rootPath_ = rootPath;
    serverName_ = QFileInfo(command.first()).completeBaseName();
    const LaunchPlan plan = planLaunch(command.first(), command.mid(1), [](const QString& path) { return QFileInfo(path).isFile(); });
    if (!plan.error.isEmpty()) {
        emit logMessage(plan.error);
        return false;
    }
    process_ = new QProcess(this);
    process_->setProgram(plan.program);
    process_->setArguments(plan.arguments);
#ifdef Q_OS_WIN
    process_->setNativeArguments(plan.nativeArguments);
#endif
    process_->setWorkingDirectory(rootPath);
    // 伺服器的 stderr 只拿來除錯，直接丟掉，避免管線塞滿卡住伺服器
    // The server's stderr is for debugging only; discarding it keeps a full pipe from stalling the server.
    process_->setStandardErrorFile(QProcess::nullDevice());
    connect(process_, &QProcess::readyReadStandardOutput, this, &LspClient::onReadyRead);
    connect(process_, &QProcess::finished, this, [this](int, QProcess::ExitStatus status) {
        const bool crashed = !stopping_ || status == QProcess::CrashExit;
        ready_ = false;
        const auto handlers = pending_;
        pending_.clear();
        for (const ResponseHandler& handler : handlers) {
            handler(QJsonValue(), errorObject(kRequestCancelled, "server stopped"));
        }
        emit stopped(crashed);
    });
    process_->start();
    if (!process_->waitForStarted()) {
        emit logMessage(QStringLiteral("Could not start %1: %2").arg(command.first(), process_->errorString()));
        process_->deleteLater();
        process_ = nullptr;
        return false;
    }
    const int id = nextId_++;
    pending_.insert(id, [this](const QJsonValue& result, const QJsonObject& error) {
        if (!error.isEmpty()) {
            emit logMessage(QStringLiteral("initialize failed: %1").arg(error.value("message").toString()));
            return;
        }
        onInitialized(result);
    });
    sendNow({{"jsonrpc", "2.0"}, {"id", id}, {"method", "initialize"}, {"params", initializeParams()}});
    return true;
}

void LspClient::stop() {
    if (!isRunning() || stopping_) {
        return;
    }
    stopping_ = true;
    request("shutdown", QJsonValue(), this, [this](const QJsonValue&, const QJsonObject&) {
        sendNow({{"jsonrpc", "2.0"}, {"method", "exit"}});
    });
    QTimer::singleShot(kShutdownTimeoutMs, this, [this] {
        if (isRunning()) {
            process_->kill();
        }
    });
}

bool LspClient::isRunning() const {
    return process_ != nullptr && process_->state() != QProcess::NotRunning;
}

QJsonObject LspClient::initializeParams() const {
    const QJsonObject textDocument{
        {"synchronization", QJsonObject{{"didSave", true}, {"dynamicRegistration", false}}},
        {"completion",
         QJsonObject{{"completionItem", QJsonObject{{"snippetSupport", false},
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
        {"publishDiagnostics", QJsonObject{{"relatedInformation", false}}},
    };
    const QJsonObject workspace{
        {"workspaceFolders", true},
        {"configuration", true},
        {"applyEdit", true},
        {"workspaceEdit", QJsonObject{{"documentChanges", true}}},
        {"executeCommand", QJsonObject{}},
    };
    const QString rootUri = pathToUri(rootPath_);
    return {
        {"processId", static_cast<qint64>(QCoreApplication::applicationPid())},
        {"clientInfo", QJsonObject{{"name", "JEditorNative"}}},
        {"rootUri", rootUri},
        {"rootPath", rootPath_},
        {"workspaceFolders", QJsonArray{QJsonObject{{"uri", rootUri}, {"name", QFileInfo(rootPath_).fileName()}}}},
        {"capabilities", QJsonObject{{"textDocument", textDocument},
                                     {"workspace", workspace},
                                     {"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}}}},
    };
}

void LspClient::onInitialized(const QJsonValue& result) {
    capabilities_ = result.toObject().value("capabilities").toObject();
    sendNow({{"jsonrpc", "2.0"}, {"method", "initialized"}, {"params", QJsonObject{}}});
    ready_ = true;
    const QList<QJsonObject> queued = std::exchange(queued_, {});
    for (const QJsonObject& message : queued) {
        sendNow(message);
    }
    emit ready();
}

int LspClient::request(const QString& method, const QJsonValue& params, QObject* context, ResponseHandler handler) {
    const int id = nextId_++;
    // 回應到達時 context 已經不在（例如分頁關了），就不呼叫處理函式
    // When the context is gone by the time the answer arrives (a closed tab, say), the handler is not called.
    const QPointer<QObject> guard(context);
    pending_.insert(id, [guard, handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
        if (guard != nullptr) {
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

void LspClient::notify(const QString& method, const QJsonValue& params) {
    send({{"jsonrpc", "2.0"}, {"method", method}, {"params", params}});
}

void LspClient::cancelRequest(int id) {
    if (pending_.remove(id) && ready_) {
        notify("$/cancelRequest", QJsonObject{{"id", id}});
    }
}

bool LspClient::supports(const QString& provider) const {
    const QJsonValue value = capabilities_.value(provider);
    return value.isObject() || (value.isBool() && value.toBool());
}

LspClient::SyncKind LspClient::syncKind() const {
    const QJsonValue sync = capabilities_.value("textDocumentSync");
    const int kind = sync.isObject() ? sync.toObject().value("change").toInt() : sync.toInt();
    return kind == 2 ? SyncKind::Incremental : (kind == 1 ? SyncKind::Full : SyncKind::None);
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
    emit messageSent(message);
    if (process_ != nullptr && process_->state() == QProcess::Running) {
        process_->write(MessageFramer::encode(message));
    }
}

void LspClient::onReadyRead() {
    framer_.append(process_->readAllStandardOutput());
    while (const std::optional<QByteArray> body = framer_.next()) {
        QJsonParseError parseError{};
        const QJsonDocument document = QJsonDocument::fromJson(*body, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            emit logMessage(QStringLiteral("Unreadable message from %1: %2").arg(serverName_, parseError.errorString()));
            continue;
        }
        processMessage(document.object());
    }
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
        // 沒有額外設定：每個項目都回 null，伺服器用它自己的預設值
        // No settings of our own: null for every item, so the server uses its defaults.
        QJsonArray items;
        const qsizetype count = message.value("params").toObject().value("items").toArray().size();
        for (qsizetype i = 0; i < count; ++i) {
            items.append(QJsonValue::Null);
        }
        reply.insert("result", items);
    } else if (method == "workspace/applyEdit") {
        // 同步套用後才回覆，伺服器收到 applied 時編輯已經在文件裡
        // Applied synchronously before replying, so the edit is in the documents when the server reads "applied".
        const bool listening = isSignalConnected(QMetaMethod::fromSignal(&LspClient::workspaceEditRequested));
        if (listening) {
            emit workspaceEditRequested(parseWorkspaceEdit(message.value("params").toObject().value("edit")));
        }
        reply.insert("result", QJsonObject{{"applied", listening}});
    } else if (method == "workspace/workspaceFolders") {
        reply.insert("result", QJsonArray{QJsonObject{{"uri", pathToUri(rootPath_)}, {"name", QFileInfo(rootPath_).fileName()}}});
    } else if (method == "client/registerCapability" || method == "client/unregisterCapability"
               || method == "window/workDoneProgress/create" || method == "window/showMessageRequest") {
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
        emit diagnosticsPublished(uriToPath(params.value("uri").toString()), params.value("diagnostics").toArray());
    } else if (method == "window/logMessage" || method == "window/showMessage") {
        emit logMessage(params.value("message").toString());
    }
}

}  // namespace je
