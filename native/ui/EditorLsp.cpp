#include "ui/EditorLsp.h"

#include "core/ExtraLanguageServers.h"
#include "core/LspClient.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/LinterLsp.h"
#include "ui/LspManager.h"
#include "ui/PytestFixtureAssist.h"

#include <QFutureWatcher>
#include <QInputDialog>
#include <QtConcurrentRun>
#include <QToolTip>

#include <memory>

namespace je {

namespace {

constexpr int kMaxTooltipLength = 3000;

}  // namespace

EditorLsp::EditorLsp(CodeEditor* editor, LspManager* manager, EditorLsp* owner)
    : QObject(editor), editor_(editor), manager_(manager), owner_(owner) {
    setupCompletion();

    // 被動連結不同步文件：同一份文件由 owner 負責 / A passive link does not sync: the owner owns the document.
    if (owner_ == nullptr) {
        connect(editor_->mirror(), &DocumentMirror::changed, this, &EditorLsp::onChanged);
        connect(editor_->mirror(), &DocumentMirror::reset, this, &EditorLsp::onReset);
        connect(editor_, &CodeEditor::saved, this, &EditorLsp::onSaved);
        // 檔案在專案樹裡改名：對伺服器而言和另存新檔一樣 / A rename in the project tree is a Save As to the server.
        connect(editor_, &CodeEditor::pathChanged, this, &EditorLsp::onSaved);
    }
    connect(editor_, &CodeEditor::hoverRequested, this, &EditorLsp::onHover);
    connect(editor_, &CodeEditor::definitionRequested, this, &EditorLsp::goToDefinition);
    diagnosticsLink_ = connect(manager_, &LspManager::diagnosticsChanged, this, [this](const QString& path) {
        if (pathKey(path) == pathKey(editor_->filePath())) {
            editor_->setDiagnostics(manager_->diagnostics(path));
        }
    });
    connect(manager_, &LspManager::clientStarted, this, [this](const QString& languageId, LspClient* client) {
        if (languageId == editor_->languageId() && client != client_) {
            attach(client);
        }
    });
    attach(manager_->clientFor(editor_->languageId()));
    // 第二個伺服器（Python 的 ruff）跟著同一個編輯器；它的修正經由這裡送到視窗
    // The second server (ruff for Python) follows the same editor; its fixes reach the window through here.
    if (owner_ == nullptr) {
        auto* linter = new LinterLsp(editor_, manager_);
        connect(editor_, &CodeEditor::largeFileModeEntered, linter, &QObject::deleteLater);
        connect(linter, &LinterLsp::workspaceEditRequested, this, &EditorLsp::workspaceEditRequested);
        new PytestFixtureInspection(editor_, manager_, this);
    }
    editor_->setDiagnostics(manager_->diagnostics(editor_->filePath()));
    setupSignatureHelp();
}

EditorLsp::~EditorLsp() {
    // 分頁關閉時，這裡由編輯器的解構執行，編輯器的成員已經不在了。didClose 會讓管理員發出 diagnosticsChanged，所以要先
    // 斷線，免得回頭去改拆到一半的編輯器。管理員可能更早被刪掉，因此用連線代號而不是 manager_ 來斷。
    // When a tab closes, this runs inside the editor's own destruction, after its members are gone. didClose makes the
    // manager emit diagnosticsChanged, so that link is cut first or it would write to a half-destroyed editor. The
    // manager may already be gone too, hence the connection handle rather than manager_.
    disconnect(diagnosticsLink_);
    const QSignalBlocker blocker(this);
    closeDocument();
}

bool EditorLsp::ready() const {
    if (owner_ != nullptr) {
        return client_ != nullptr && client_ == owner_->client_ && owner_->ready();
    }
    return client_ != nullptr && client_->isReady() && opened_;
}

bool EditorLsp::supports(const QString& provider) const {
    return ready() && (provider.isEmpty() || client_->supports(provider));
}

QJsonObject EditorLsp::serverCapabilities() const {
    return ready() ? client_->capabilities() : QJsonObject();
}

bool EditorLsp::sendRequest(const QString& method, const QJsonValue& params, const QString& provider,
                            std::function<void(const QJsonValue&)> handler) {
    if (!supports(provider)) {
        return false;
    }
    client_->request(method, params, this, [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
        handler(error.isEmpty() ? result : QJsonValue());
    });
    return true;
}

void EditorLsp::attach(LspClient* client) {
    // clientFor 啟動時會先發出 clientStarted，再回傳同一個 client。
    // clientFor emits clientStarted before returning the same client. Open each document only once.
    if (client == client_) {
        if (client && !owner_ && !opened_ && client->isReady()) {
            openDocument();
        }
        return;
    }
    if (client_) {
        disconnect(client_, nullptr, this, nullptr);
    }
    endSession();
    client_ = client;
    if (!client || owner_) {
        return;
    }
    connect(client, &LspClient::stopped, this, &EditorLsp::endSession);
    connect(client, &QObject::destroyed, this, &EditorLsp::endSession);
    if (client->isReady()) {
        openDocument();
    } else {
        connect(client, &LspClient::ready, this, &EditorLsp::openDocument, Qt::SingleShotConnection);
    }
}

QJsonObject EditorLsp::documentId() const {
    if (owner_ != nullptr) {
        return owner_->documentId();
    }
    return {{"uri", pathToUri(openedPath_)}};
}

QJsonObject EditorLsp::positionParams(int position) const {
    return {{"textDocument", documentId()}, {"position", toJson(editor_->lspPosition(position))}};
}

void EditorLsp::openDocument() {
    if (client_ == nullptr || editor_->filePath().isEmpty()) {
        return;
    }
    openedPath_ = editor_->filePath();
    version_ = client_->nextDocumentVersion(openedPath_);
    client_->notify("textDocument/didOpen",
                    QJsonObject{{"textDocument", QJsonObject{{"uri", pathToUri(openedPath_)},
                                                             {"languageId", editor_->languageId()},
                                                             {"version", version_},
                                                             {"text", editor_->currentText()}}}});
    opened_ = true;
    ++generation_;
    emit sessionChanged();
}

void EditorLsp::closeDocument() {
    if (opened_ && client_ != nullptr) {
        client_->notify("textDocument/didClose", QJsonObject{{"textDocument", documentId()}});
    }
    endSession();
}

void EditorLsp::endSession() {
    if (opened_) {
        opened_ = false;
        ++generation_;
        emit sessionChanged();
    }
}

int EditorLsp::requestUsageCount(int position, QObject* context, std::function<void(std::optional<int>)> handler) {
    if (!supports(QStringLiteral("referencesProvider"))) {
        return -1;
    }
    QJsonObject params = positionParams(position);
    params.insert("context", QJsonObject{{"includeDeclaration", false}});
    return client_->request("textDocument/references", params, context,
                            [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
        if (!error.isEmpty() || (!result.isArray() && !result.isNull())) {
            handler(std::nullopt);
        } else {
            handler(static_cast<int>(result.toArray().size()));
        }
    });
}

void EditorLsp::cancelUsageCount(int requestId, quint64 generation) {
    if (client_ && generation == sessionGeneration() && requestId >= 0) {
        client_->cancelRequest(requestId);
    }
}

void EditorLsp::onChanged(const DocumentChange& change) {
    if (!opened_ || client_ == nullptr) {
        return;
    }
    QJsonObject content{{"text", change.insertedText}};
    if (client_->syncKind() == LspClient::SyncKind::Incremental) {
        const LspRange range{{change.start.row, change.start.column}, {change.oldEnd.row, change.oldEnd.column}};
        content.insert("range", toJson(range));
    } else {
        content.insert("text", editor_->currentText());
    }
    client_->notify("textDocument/didChange",
                    QJsonObject{{"textDocument", QJsonObject{{"uri", pathToUri(openedPath_)}, {"version", ++version_}}},
                                {"contentChanges", QJsonArray{content}}});
}

void EditorLsp::onReset() {
    if (!opened_ || client_ == nullptr) {
        return;
    }
    client_->notify("textDocument/didChange",
                    QJsonObject{{"textDocument", QJsonObject{{"uri", pathToUri(openedPath_)}, {"version", ++version_}}},
                                {"contentChanges", QJsonArray{QJsonObject{{"text", editor_->currentText()}}}}});
}

int EditorLsp::resendText(const LspClient* client) {
    if (owner_ != nullptr) {
        return owner_->resendText(client);
    }
    if (client == client_) {
        onReset();
        return opened_ ? version_ : 0;
    }
    LinterLsp* others = linter();
    return others != nullptr ? others->resendText(client) : 0;
}

void EditorLsp::onSaved(const QString& path) {
    if (pathKey(path) != pathKey(openedPath_)) {
        // 另存新檔：對伺服器而言是關掉舊檔、開新檔 / Save As: close the old document and open the new one.
        closeDocument();
        attach(manager_->clientFor(editor_->languageId()));
        return;
    }
    if (opened_ && client_ != nullptr) {
        client_->notify("textDocument/didSave", QJsonObject{{"textDocument", documentId()}, {"text", editor_->currentText()}});
    }
}

void EditorLsp::onHover(int position, const QPoint& globalPos) {
    const quint64 serial = ++hoverSerial_;
    // pytest fixture 參數顯示 fixture 的簽名、範圍與 docstring；語言伺服器只知道它是參數
    // A pytest fixture parameter shows the fixture's signature, scope and docstring; the server only sees a parameter.
    const bool fixture = requestPytestFixture(editor_, manager_->projectRoot(), position, this,
                                              [this, position, globalPos, serial](const std::optional<PytestFixture>& found) {
        if (serial != hoverSerial_) {
            return;
        }
        if (found) {
            QToolTip::showText(globalPos, describePytestFixture(*found, manager_->projectRoot()).left(kMaxTooltipLength), editor_);
        } else {
            hoverFromServer(position, globalPos, serial);
        }
    });
    if (!fixture) {
        hoverFromServer(position, globalPos, serial);
    }
}

void EditorLsp::hoverFromServer(int position, const QPoint& globalPos, quint64 serial) {
    if (!ready() || !client_->supports("hoverProvider")) {
        showExtraHover(position, globalPos, serial);
        return;
    }
    if (hoverRequest_ >= 0) {
        client_->cancelRequest(hoverRequest_);
    }
    hoverRequest_ = client_->request("textDocument/hover", positionParams(position), this,
                                     [this, position, globalPos, serial](const QJsonValue& result, const QJsonObject& error) {
                                         hoverRequest_ = -1;
                                         const QString text = error.isEmpty() ? parseHoverText(result) : QString();
                                         if (!text.isEmpty()) {
                                             QToolTip::showText(globalPos, text.left(kMaxTooltipLength), editor_);
                                         } else {
                                             showExtraHover(position, globalPos, serial);
                                         }
                                     });
}

// 主要伺服器沒有內容時才問附加伺服器（例如 Tailwind 的 class 說明），全部回來後一起顯示
// The additional servers (Tailwind's class docs, say) are asked only when the primary has nothing; their texts show
// together once all have answered.
void EditorLsp::showExtraHover(int position, const QPoint& globalPos, quint64 serial) {
    const QList<QPointer<LspClient>> servers = extraClients(QStringLiteral("hoverProvider"));
    if (servers.isEmpty()) {
        return;
    }
    struct Gather {
        QStringList texts;
        qsizetype pending = 0;
    };
    auto gather = std::make_shared<Gather>();
    gather->texts.resize(servers.size());
    gather->pending = servers.size();
    const QJsonObject params{{"textDocument", QJsonObject{{"uri", pathToUri(editor_->filePath())}}},
                             {"position", toJson(editor_->lspPosition(position))}};
    for (qsizetype i = 0; i < servers.size(); ++i) {
        servers.at(i)->request("textDocument/hover", params, this,
                               [this, gather, i, globalPos, serial](const QJsonValue& result, const QJsonObject& error) {
                                   gather->texts[i] = error.isEmpty() ? parseHoverText(result) : QString();
                                   if (--gather->pending > 0 || serial != hoverSerial_) {
                                       return;
                                   }
                                   const QString text = mergeHoverText(QString(), gather->texts);
                                   if (!text.isEmpty()) {
                                       QToolTip::showText(globalPos, text.left(kMaxTooltipLength), editor_);
                                   }
                               });
    }
}

void EditorLsp::showDocumentation() {
    const QRect rect = editor_->cursorRect();
    onHover(editor_->textCursor().position(), editor_->viewport()->mapToGlobal(rect.bottomLeft()));
}

void EditorLsp::goToDefinition(int position) {
    // pytest fixture 參數跳到 fixture 的定義（類別、模組、最近的 conftest.py），其餘交給語言伺服器
    // A pytest fixture parameter goes to the fixture (class, module, nearest conftest.py); the rest is the server's.
    const int revision = editor_->textRevision();
    const bool fixture = requestPytestFixture(editor_, manager_->projectRoot(), position, this,
                                              [this, position, revision](const std::optional<PytestFixture>& found) {
        if (found && !found->isBuiltin()) {
            emit locationRequested(found->file, LspPosition{found->line, found->column});
        } else if (editor_->textRevision() == revision) {
            definitionFromServer(position);
        }
    });
    if (!fixture) {
        definitionFromServer(position);
    }
}

void EditorLsp::definitionFromServer(int position) {
    if (!ready()) {
        emit message(tr("No language server for this file"));
        return;
    }
    client_->request("textDocument/definition", positionParams(position), this,
                     [this](const QJsonValue& result, const QJsonObject& error) {
                         const QList<LspLocation> locations = error.isEmpty() ? parseLocations(result) : QList<LspLocation>{};
                         if (locations.isEmpty()) {
                             emit message(tr("No definition found"));
                             return;
                         }
                         emit locationRequested(locations.first().path, locations.first().range.start);
                     });
}

void EditorLsp::findUsages(bool includeDeclaration, std::function<void(const QJsonValue&)> receive) {
    if (!ready() || !client_->supports("referencesProvider")) {
        emit message(tr("The language server cannot find usages"));
        return;
    }
    QJsonObject params = positionParams(editor_->textCursor().position());
    params.insert("context", QJsonObject{{"includeDeclaration", includeDeclaration}});
    client_->request("textDocument/references", params, this,
                     [this, receive = std::move(receive)](const QJsonValue& result, const QJsonObject& error) {
                         if (!error.isEmpty()) {
                             emit message(error.value("message").toString());
                             return;
                         }
                         receive(result);
                     });
}

void EditorLsp::rename() {
    if (!ready() || !client_->supports("renameProvider")) {
        emit message(tr("The language server cannot rename"));
        return;
    }
    const QTextCursor cursor = editor_->textCursor();
    const QString current = editor_->wordAt(cursor);
    if (current.isEmpty()) {
        return;
    }
    bool accepted = false;
    const int revision = editor_->textRevision();
    const auto source = editor_->filePath();
    const QPointer<EditorLsp> self(this);
    const QString newName =
        QInputDialog::getText(editor_, tr("Rename"), tr("Rename '%1' to:").arg(current), QLineEdit::Normal, current, &accepted);
    // 對話框是模態迴圈：期間分頁可能關閉、伺服器可能停止、檔案可能重新載入
    // The dialog runs a nested event loop: the tab may close, the server stop or the file reload meanwhile.
    if (!self || !accepted || newName.isEmpty() || newName == current || !ready() || editor_->textRevision() != revision
        || editor_->filePath() != source) {
        return;
    }
    QJsonObject params = positionParams(cursor.position());
    params.insert("newName", newName);
    client_->request("textDocument/rename", params, this, [this, revision, source](const QJsonValue& result, const QJsonObject& error) {
        if (!error.isEmpty()) {
            emit message(error.value("message").toString());
            return;
        }
        auto* watcher = new QFutureWatcher<WorkspaceEdits>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, revision, source] {
            watcher->deleteLater();
            if (editor_->textRevision() != revision || editor_->filePath() != source) {
                emit message(tr("The document changed. Retry the rename."));
                return;
            }
            const auto edits = watcher->result();
            if (edits.isEmpty()) {
                emit message(tr("Nothing to rename"));
                return;
            }
            emit workspaceEditRequested(edits);
        });
        watcher->setFuture(QtConcurrent::run(checkedWorkspaceEdit, result));
    });
}

bool EditorLsp::canListSymbols() const {
    return ready() && client_->supports("documentSymbolProvider");
}

void EditorLsp::requestSymbols(std::function<void(const QList<SymbolEntry>&)> handler) {
    if (!ready() || !client_->supports("documentSymbolProvider")) {
        emit message(tr("The language server cannot list symbols"));
        return;
    }
    client_->request("textDocument/documentSymbol", QJsonObject{{"textDocument", documentId()}}, this,
                     [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
                         if (error.isEmpty()) {
                             handler(parseDocumentSymbols(result));
                         }
                     });
}

}  // namespace je
