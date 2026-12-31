#pragma once

#include "core/LspTypes.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

namespace je {

class RpcProcess;

/// 透過標準輸入輸出與一個語言伺服器對話的 JSON-RPC 用戶端。
/// A JSON-RPC client talking to one language server over standard input and output.
///
/// Requests and notifications made before the server has answered `initialize` are queued and sent
/// once it has. Every callback runs on the thread that owns this object.
class LspClient : public QObject {
    Q_OBJECT

public:
    /// 回應的處理函式；error 為空物件表示成功 / A response handler; an empty error means success.
    using ResponseHandler = std::function<void(const QJsonValue& result, const QJsonObject& error)>;

    enum class SyncKind { None = 0, Full = 1, Incremental = 2 };

    explicit LspClient(QObject* parent = nullptr);
    ~LspClient() override;

    /// 回傳是否接受啟動請求，後續失敗由 stopped 回報。
    /// Returns whether launch was accepted. Later failures are reported through stopped.
    bool start(const QStringList& command, const QString& rootPath, const QStringList& workspaceFolders = {},
               const QProcessEnvironment& environment = QProcessEnvironment(QProcessEnvironment::InheritFromParent));
    /// 伺服器用 workspace/configuration 詢問時的答案：區段名稱 → 內容；沒有列出的區段回 null。
    /// The answers to workspace/configuration: section name → value; a section not listed gets null.
    void setConfiguration(const QJsonObject& sections) { configuration_ = sections; }
    /// 若伺服器未訂閱資料夾變更，就需要以新清單重新初始化。
    /// A server that did not register for folder changes needs a fresh initialization.
    bool setWorkspaceFolders(const QStringList& folders);
    /// 檔案在磁碟上變了（FileEvent 陣列）。只送給登記過的伺服器；沒有這個通知，伺服器對沒開啟的檔案會一直用舊內容。
    /// Files changed on disk (an array of FileEvent). Sent only to servers that registered; without it a server keeps
    /// using the old content of files that are not open.
    void reportFileChanges(const QJsonArray& events);

    /// 依協定關閉伺服器，逾時就強制結束 / Shut the server down by the protocol, killing it on timeout.
    void stop();

    bool isRunning() const;
    bool isReady() const { return ready_ && shutdown_ == Shutdown::None; }
    QString serverName() const { return serverName_; }

    int nextDocumentVersion(const QString& path) const;
    /// 開著的文件只收目前版本的結果；關著的只收沒有註明版本的，註明的屬於關閉前的內容
    /// An open document takes only results for its current version. A closed one takes only those without a version, for one with a version
    /// belongs to what the document held before it was closed.
    bool acceptsDiagnostics(const QString& path, int version) const;

    /// 送出請求，回傳請求編號；context 消失後不再呼叫 handler。
    /// Send a request and return its id; handler is not called once context has been destroyed.
    int request(const QString& method, const QJsonValue& params, QObject* context, ResponseHandler handler);
    void notify(const QString& method, const QJsonValue& params);
    /// 文件目前是否由編輯器開啟（didOpen 之後、didClose 之前）/ Whether an editor has the document open (between didOpen and didClose).
    bool hasOpenDocument(const QString& path) const { return openDocuments_.contains(pathKey(path)); }

    /// 替沒有分頁的檔案暫時開啟文件，伺服器才會真的分析它。回傳文件的版本；分頁已經開著時什麼都不做並回傳 0。
    /// 分頁在這段時間開啟同一個檔案時，暫時的文件會先關掉，所以伺服器不會看到重複的開啟。
    /// Open a document for a while for a file without a tab, so that the server really analyses it. Returns the document's
    /// version, or 0, doing nothing, when a tab has it open. When a tab opens the same file meanwhile, the temporary document is
    /// closed first, so the server never sees it opened twice.
    int lend(const QString& path, const QString& languageId, const QString& text);
    /// 每次 lend 之後都要呼叫一次 / Call once after every lend.
    void giveBack(const QString& path);
    bool isLent(const QString& path) const { return lent_.contains(pathKey(path)); }
    /// 取消請求；之後到達的回應會被忽略 / Cancel a request; a response arriving later is ignored.
    void cancelRequest(int id);

    const QJsonObject& capabilities() const { return capabilities_; }
    /// 伺服器是否提供某功能，例如 "hoverProvider" / Whether the server offers a feature, e.g. "hoverProvider".
    bool supports(const QString& provider) const;
    SyncKind syncKind() const;
    /// 補全的觸發字元 / The characters that trigger completion.
    QStringList completionTriggers() const;
    /// 補全項目可以用 completionItem/resolve 補齊 / Completion items can be completed with completionItem/resolve.
    bool resolvesCompletions() const;
    /// 簽名說明的觸發與重新觸發字元 / The characters that trigger or re-trigger signature help.
    QStringList signatureTriggers() const;

    /// 處理一則已解碼的訊息；傳輸層與測試都由此進入。
    /// Handle one decoded message; the transport and the tests both come in here.
    void processMessage(const QJsonObject& message);

signals:
    void ready();
    /// version 是結果對應的文件版本，伺服器沒說就是 -1 / version is the document version of the result; -1 when not stated.
    void diagnosticsPublished(const QString& path, const QJsonArray& diagnostics, int version);
    /// 編輯器關閉了文件；借用後歸還的不算 / An editor closed the document. Giving back a lent one does not count.
    void documentClosed(const QString& path);
    /// 分段回傳的結果（$/progress）/ Part of a result (`$/progress`).
    void partialResult(const QJsonValue& token, const QJsonValue& value);
    void logMessage(const QString& text);
    void stopped(bool crashed);
    /// 伺服器要求套用一組編輯（workspace/applyEdit），例如執行快速修正的指令之後。
    /// The server asks for a set of edits to be applied (workspace/applyEdit), e.g. after a quick-fix command.
    void workspaceEditRequested(const je::WorkspaceEdits& edits, je::WorkspaceEditReply reply);
    /// 送往伺服器的訊息（測試用）/ A message sent to the server (for tests).
    void messageSent(const QJsonObject& message);

private:
    void send(const QJsonObject& message);
    void sendNow(const QJsonObject& message);
    void onExited(bool crashed);
    void handleMessage(const QJsonObject& message);
    void handleServerRequest(const QJsonObject& message);
    void handleNotification(const QJsonObject& message);
    void updateRegistrations(const QJsonObject& params, bool add);
    void onInitialized(const QJsonValue& result);
    QJsonObject initializeParams() const;

    RpcProcess* process_ = nullptr;
    QHash<int, ResponseHandler> pending_;
    QList<QJsonObject> queued_;
    QJsonObject capabilities_;
    QJsonObject configuration_;
    QString rootPath_;
    QJsonArray workspaceFolders_;
    QSet<QString> folderSubscriptions_;
    QSet<QString> fileSubscriptions_;
    // 以下都以 pathKey 為鍵：伺服器回傳的 URI，磁碟機代號的大小寫可能和我們送出的不同
    // These are keyed by pathKey, for the URI that a server returns may spell the drive letter in another case than the one we sent.
    QSet<QString> openDocuments_;
    // 關閉再開也不能重用版本，避免套用上一次的診斷。
    // Keep the last version across a reopen to reject diagnostics from the earlier session.
    QHash<QString, int> documentVersions_;
    struct Lent {
        int users = 0;
        int version = 1;
    };
    QHash<QString, Lent> lent_;
    QString serverName_;
    int nextId_ = 1;
    bool ready_ = false;
    enum class Shutdown { None, Requested, Exiting };
    Shutdown shutdown_ = Shutdown::None;
};

}  // namespace je
