#include "ui/EditorLsp.h"
#include "ui/UiMetrics.h"

#include "core/Interpreter.h"
#include "core/LanguageServers.h"
#include "core/LspClient.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/LinterLsp.h"
#include "ui/LspManager.h"
#include "ui/TextActions.h"

#include <QAbstractItemView>
#include <QCompleter>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QtConcurrentRun>
#include <QProcess>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QTimer>
#include <QToolTip>

namespace je {

namespace {

constexpr int kAutoCompleteDelayMs = 150;
constexpr int kMaxTooltipLength = 3000;
constexpr int kEntryIndexRole = Qt::UserRole + 1;
constexpr int kFilterRole = Qt::UserRole + 2;
constexpr int kPopupWidth = 520;
constexpr int kRuffTimeoutMs = 15000;

bool isIdentifierText(const QString& text) {
    return text.size() == 1 && (text[0].isLetterOrNumber() || text[0] == u'_');
}

}  // namespace

EditorLsp::EditorLsp(CodeEditor* editor, LspManager* manager, EditorLsp* owner)
    : QObject(editor),
      editor_(editor),
      manager_(manager),
      owner_(owner),
      completer_(new QCompleter(this)),
      model_(new QStandardItemModel(this)),
      autoCompleteTimer_(new QTimer(this)) {
    completer_->setModel(model_);
    completer_->setWidget(editor_);
    completer_->setCompletionMode(QCompleter::PopupCompletion);
    completer_->setCaseSensitivity(Qt::CaseInsensitive);
    completer_->setFilterMode(Qt::MatchContains);
    completer_->setCompletionRole(kFilterRole);
    completer_->setMaxVisibleItems(12);
    completer_->popup()->setFont(editor_->font());
    editor_->setCompleter(completer_);
    connect(completer_, qOverload<const QModelIndex&>(&QCompleter::activated), this, &EditorLsp::insertCompletion);

    autoCompleteTimer_->setSingleShot(true);
    autoCompleteTimer_->setInterval(kAutoCompleteDelayMs);
    connect(autoCompleteTimer_, &QTimer::timeout, this, [this] { requestCompletion(false); });

    // 被動連結不同步文件：同一份文件由 owner 負責 / A passive link does not sync: the owner owns the document.
    if (owner_ == nullptr) {
        connect(editor_->mirror(), &DocumentMirror::changed, this, &EditorLsp::onChanged);
        connect(editor_->mirror(), &DocumentMirror::reset, this, &EditorLsp::onReset);
        connect(editor_, &CodeEditor::saved, this, &EditorLsp::onSaved);
        // 檔案在專案樹裡改名：對伺服器而言和另存新檔一樣 / A rename in the project tree is a Save As to the server.
        connect(editor_, &CodeEditor::pathChanged, this, &EditorLsp::onSaved);
    }
    connect(editor_, &CodeEditor::typed, this, &EditorLsp::onTyped);
    connect(editor_, &CodeEditor::completionShortcut, this, [this] { requestCompletion(true); });
    connect(editor_, &CodeEditor::hoverRequested, this, &EditorLsp::onHover);
    connect(editor_, &CodeEditor::definitionRequested, this, &EditorLsp::goToDefinition);
    connect(manager_, &LspManager::diagnosticsChanged, this, [this](const QString& path) {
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
    }
    editor_->setDiagnostics(manager_->diagnostics(editor_->filePath()));
    setupSignatureHelp();
}

EditorLsp::~EditorLsp() {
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
    version_ = 1;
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

void EditorLsp::requestCompletion(bool explicitRequest, const QString& triggerCharacter) {
    if (!ready() || !client_->supports("completionProvider")) {
        if (explicitRequest) {
            emit message(tr("No language server for completion"));
        }
        return;
    }
    const int position = editor_->textCursor().position();
    if (!explicitRequest && triggerCharacter.isEmpty() && position - editor_->identifierStart(position) < 1) {
        return;
    }
    if (completionRequest_ >= 0) {
        client_->cancelRequest(completionRequest_);
    }
    completionStart_ = editor_->identifierStart(position);
    QJsonObject context{{"triggerKind", triggerCharacter.isEmpty() ? 1 : 2}};
    if (!triggerCharacter.isEmpty()) {
        context.insert("triggerCharacter", triggerCharacter);
    }
    QJsonObject params = positionParams(position);
    params.insert("context", context);
    const int expectedVersion = version_;
    completionRequest_ = client_->request(
        "textDocument/completion", params, this,
        [this, expectedVersion, position](const QJsonValue& result, const QJsonObject& error) {
            completionRequest_ = -1;
            if (!error.isEmpty()) {
                return;
            }
            // 回應到達前游標已離開這個字：丟掉 / The cursor left the word before the answer came: drop it.
            const int now = editor_->textCursor().position();
            if (now < completionStart_ || (version_ != expectedVersion && now < position)) {
                return;
            }
            showCompletions(parseCompletions(result));
        });
}

void EditorLsp::showCompletions(const QList<CompletionEntry>& entries) {
    entries_ = entries;
    model_->clear();
    for (int i = 0; i < entries_.size(); ++i) {
        const CompletionEntry& entry = entries_[i];
        QString display = completionKindMarker(entry.kind) + QStringLiteral("  ") + entry.label;
        if (!entry.detail.isEmpty()) {
            display += QStringLiteral("   ") + entry.detail.left(60);
        }
        auto* item = new QStandardItem(display);
        item->setData(i, kEntryIndexRole);
        item->setData(entry.filterText, kFilterRole);
        item->setToolTip(entry.detail);
        model_->appendRow(item);
    }
    if (entries_.isEmpty()) {
        completer_->popup()->hide();
        return;
    }
    updateCompletionPrefix();
}

void EditorLsp::updateCompletionPrefix() {
    const int position = editor_->textCursor().position();
    if (completionStart_ < 0 || position < completionStart_) {
        completer_->popup()->hide();
        return;
    }
    completer_->setCompletionPrefix(editor_->currentText().mid(completionStart_, position - completionStart_));
    if (completer_->completionCount() == 0) {
        completer_->popup()->hide();
        return;
    }
    completer_->popup()->setCurrentIndex(completer_->completionModel()->index(0, 0));
    QRect rect = editor_->cursorRect();
    rect.translate(editor_->viewport()->x(), 0);
    rect.setWidth(scaled(kPopupWidth));
    completer_->complete(rect);
}

void EditorLsp::insertCompletion(const QModelIndex& index) {
    const int entryIndex = index.data(kEntryIndexRole).toInt();
    if (entryIndex < 0 || entryIndex >= entries_.size()) {
        return;
    }
    const CompletionEntry& entry = entries_[entryIndex];
    QTextCursor cursor = editor_->textCursor();
    const int position = cursor.position();
    cursor.beginEditBlock();
    if (entry.hasEdit) {
        const int start = editor_->positionAt(entry.edit.range.start);
        const int end = std::max(position, editor_->positionAt(entry.edit.range.end));
        cursor.setPosition(start);
        cursor.setPosition(end, QTextCursor::KeepAnchor);
        cursor.insertText(entry.edit.newText);
    } else {
        cursor.setPosition(completionStart_);
        cursor.setPosition(position, QTextCursor::KeepAnchor);
        cursor.insertText(entry.insertText);
    }
    cursor.endEditBlock();
    editor_->setTextCursor(cursor);
    completer_->popup()->hide();
}

void EditorLsp::onTyped(const QString& text) {
    const bool popupVisible = completer_->popup()->isVisible();
    const bool trigger = client_ != nullptr && client_->completionTriggers().contains(text);
    if (popupVisible) {
        if (text == QStringLiteral("\b") || isIdentifierText(text)) {
            updateCompletionPrefix();
            return;
        }
        completer_->popup()->hide();
    }
    if (trigger) {
        autoCompleteTimer_->stop();
        requestCompletion(false, text);
    } else if (isIdentifierText(text)) {
        autoCompleteTimer_->start();
    } else {
        autoCompleteTimer_->stop();
    }
}

void EditorLsp::onHover(int position, const QPoint& globalPos) {
    if (!ready() || !client_->supports("hoverProvider")) {
        return;
    }
    if (hoverRequest_ >= 0) {
        client_->cancelRequest(hoverRequest_);
    }
    hoverRequest_ = client_->request("textDocument/hover", positionParams(position), this,
                                     [this, globalPos](const QJsonValue& result, const QJsonObject& error) {
                                         hoverRequest_ = -1;
                                         const QString text = parseHoverText(result);
                                         if (error.isEmpty() && !text.isEmpty()) {
                                             QToolTip::showText(globalPos, text.left(kMaxTooltipLength), editor_);
                                         }
                                     });
}

void EditorLsp::showDocumentation() {
    const QRect rect = editor_->cursorRect();
    onHover(editor_->textCursor().position(), editor_->viewport()->mapToGlobal(rect.bottomLeft()));
}

void EditorLsp::goToDefinition(int position) {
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
    const QString newName =
        QInputDialog::getText(editor_, tr("Rename"), tr("Rename '%1' to:").arg(current), QLineEdit::Normal, current, &accepted);
    if (!accepted || newName.isEmpty() || newName == current) {
        return;
    }
    QJsonObject params = positionParams(cursor.position());
    params.insert("newName", newName);
    const int revision = editor_->textRevision();
    const auto source = editor_->filePath();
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

void EditorLsp::format() {
    if (ready() && client_->supports("documentFormattingProvider")) {
        const QJsonObject params{{"textDocument", documentId()},
                                 {"options", QJsonObject{{"tabSize", CodeEditor::kIndentWidth}, {"insertSpaces", true}}}};
        const int expectedVersion = version_;
        client_->request("textDocument/formatting", params, this,
                         [this, expectedVersion](const QJsonValue& result, const QJsonObject& error) {
                             if (!error.isEmpty() || version_ != expectedVersion) {
                                 return;
                             }
                             editor_->applyTextEdits(parseTextEdits(result));
                         });
        return;
    }
    if (editor_->languageId() == "python") {
        formatWithRuff();
        return;
    }
    // JSON 不需要伺服器：自己排版，保留鍵的順序與註解 / JSON needs no server: format it here, keeping key order and comments.
    if (editor_->languageId().startsWith(QStringLiteral("json"))) {
        QString error;
        if (!text_actions::reformatJson(editor_, &error)) {
            emit message(tr("Cannot format JSON: %1").arg(error));
        }
        return;
    }
    emit message(tr("No formatter for this file"));
}

void EditorLsp::formatWithRuff() {
    const QString ruff = findProgram("ruff", virtualEnvBinDirs(manager_->projectRoot()));
    if (ruff.isEmpty()) {
        emit message(tr("Install ruff or a language server that formats to reformat Python"));
        return;
    }
    // 在背景跑 ruff format，原文從標準輸入送進去，結果回來才換掉文字
    // Run ruff format in the background with the text on standard input; replace the text when it answers.
    auto* process = new QProcess(this);
    const QString original = editor_->currentText();
    process->setWorkingDirectory(manager_->projectRoot());
    connect(process, &QProcess::finished, this, [this, process, original](int exitCode, QProcess::ExitStatus status) {
        process->deleteLater();
        if (status != QProcess::NormalExit || exitCode != 0) {
            emit message(tr("ruff format failed: %1").arg(QString::fromUtf8(process->readAllStandardError()).trimmed()));
            return;
        }
        if (editor_->currentText() != original) {
            emit message(tr("The file changed while formatting; formatting skipped"));
            return;
        }
        editor_->replaceAllText(QString::fromUtf8(process->readAllStandardOutput()));
    });
    QTimer::singleShot(kRuffTimeoutMs, process, [process] { process->kill(); });
    process->start(ruff, {"format", "--stdin-filename", editor_->filePath(), "-"});
    process->write(original.toUtf8());
    process->closeWriteChannel();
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
