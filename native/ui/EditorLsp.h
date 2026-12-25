#pragma once

#include "core/LspFeatures.h"
#include "core/LspTypes.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <optional>

class QTimer;

namespace je {

class CodeEditor;
class LinterLsp;
class LspClient;
class LspManager;
class SignatureHelpPopup;
struct DocumentChange;

/// 把一個 CodeEditor 接上語言伺服器：同步內容、補全、說明、跳到定義、找使用處、重新命名、排版。
/// Connects one CodeEditor to its language server: document sync, completion, documentation,
/// go to definition, find usages, rename and formatting.
class EditorLsp : public QObject {
    Q_OBJECT

public:
    /// owner 不為空時是分割畫面的被動連結：文件由 owner 開啟與同步，這裡只用同一份文件送請求。
    /// With an owner this is the passive link of a split view: the owner opens and syncs the document,
    /// and this one only sends requests about it, from the view's own caret.
    EditorLsp(CodeEditor* editor, LspManager* manager, EditorLsp* owner = nullptr);
    ~EditorLsp() override;

    void requestCompletion(bool explicitRequest, const QString& triggerCharacter = {});
    QString completionWeights() const;
    void showDocumentation();
    void goToDefinition(int position);
    /// 把整份內容再送一次，回傳新的版本；這個伺服器沒有開著它就回傳 0 / Send the whole content again and return its new version; 0
    /// when this server does not have it open.
    int resendText(const LspClient* client);
    int documentVersion() const { return owner_ ? owner_->documentVersion() : version_; }
    quint64 sessionGeneration() const { return owner_ ? owner_->sessionGeneration() : generation_; }
    int requestUsageCount(int position, QObject* context, std::function<void(std::optional<int>)> handler);
    void cancelUsageCount(int requestId, quint64 generation);
    void findUsages(bool includeDeclaration, std::function<void(const QJsonValue&)> receive);
    void rename();
    void format();
    /// 用 ruff format 排版（Python 的排版程式可選 ruff 時）/ Format with ruff format (when ruff is the chosen Python formatter).
    void formatWithRuff();
    /// 用內建的 Python 排版程式之一（ruff、black、autopep8、yapf）/ Format with one of the built-in Python formatters
    /// (ruff, black, autopep8, yapf).
    void formatWithTool(const QString& tool);
    /// 這份文件有沒有內建的整份排版方式（伺服器、Python 的排版程式或 JSON）。
    /// Whether the document has a built-in whole-document formatter (the server, a Python formatter or JSON).
    bool canFormat() const;
    void requestSymbols(std::function<void(const QList<SymbolEntry>&)> handler);
    /// 伺服器已就緒且能列出符號 / Whether the server is ready and can list symbols.
    bool canListSymbols() const;
    /// 游標處識別字的所有出現位置；伺服器不支援時回傳 false / Every use of the identifier at a position; false when unsupported.
    bool requestDocumentHighlights(int position, std::function<void(const QList<LspRange>&)> handler);

    /// 快速修正與意圖動作（Alt+Enter）/ Quick fixes and intentions (Alt+Enter).
    void showCodeActions();
    /// 參數提示（Ctrl+P）/ Parameter info (Ctrl+P).
    void showSignatureHelp();

    // 給合併的 Alt+Enter 選單用：拿到結果後才組選單；伺服器不支援時回傳 false、不呼叫 handler
    // For the combined Alt+Enter menu, which is built once the answers are in; false, with no
    // callback, when the server does not support the request.
    bool requestCodeActions(std::function<void(const QList<CodeActionEntry>&)> handler);
    bool requestSignatureParameters(int position, std::function<void(const QStringList&)> handler);
    bool requestHoverText(int position, std::function<void(const QString&)> handler);
    void applyCodeAction(const CodeActionEntry& action);
    /// 伺服器能否提供摺疊區段 / Whether the server offers folding ranges.
    bool canFold() const;
    void requestFoldingRanges(std::function<void(const QList<FoldRange>&)> handler);

    // 重構用的回呼式請求（EditorLspRefactor.cpp）/ Callback requests for refactorings (EditorLspRefactor.cpp).
    /// 某位置的定義；伺服器沒回應或不支援時 handler 收到空清單 / Definitions at a position; empty when unsupported.
    void requestDefinition(int position, std::function<void(const QList<LspLocation>&)> handler);
    /// 某位置的所有參照（不含宣告）；不支援時回傳 false / Every reference at a position, without the declaration.
    bool requestReferences(int position, std::function<void(const QList<LspLocation>&)> handler);
    /// 整理 import：伺服器的 source.organizeImports，沒有時交給檢查伺服器，再沒有就是空的編輯。
    /// Organise imports: the server's source.organizeImports, else the linter's, else an empty edit.
    void requestOrganizeImports(std::function<void(const QHash<QString, QList<LspTextEdit>>&)> handler);
    /// 選取範圍的排版；不支援時回傳 false / Format a range; false when unsupported.
    bool requestRangeFormatting(const LspRange& range, std::function<void(const QList<LspTextEdit>&)> handler);
    /// 其他功能（導覽、階層）直接送請求用：伺服器沒就緒或不支援 provider 時回傳 false，handler 不會被呼叫。
    /// 結果出錯時 handler 收到 null。
    /// For other features (navigation, hierarchies) to send their own requests: false, and no handler
    /// call, when the server is not ready or lacks the provider; the handler gets null on an error.
    bool sendRequest(const QString& method, const QJsonValue& params, const QString& provider,
                     std::function<void(const QJsonValue&)> handler);
    /// 位置請求的參數（textDocument 與 position）/ The parameters of a position request.
    QJsonObject textPositionParams(int position) const { return positionParams(position); }
    QJsonObject textDocumentId() const { return documentId(); }
    /// 伺服器是否已就緒且提供某功能 / Whether the server is ready and offers a feature.
    bool supports(const QString& provider) const;
    /// 就緒的伺服器宣告的能力；還沒就緒時為空 / What the server declared once ready; empty before that.
    QJsonObject serverCapabilities() const;

signals:
    void sessionChanged();
    void locationRequested(const QString& path, const je::LspPosition& position);
    void workspaceEditRequested(const QHash<QString, QList<je::LspTextEdit>>& edits);
    void message(const QString& text);
    /// format、formatWithTool 每次呼叫都以這個訊號結束（成功、失敗、取消或沒有排版程式）；changed 表示套用了排版結果。
    /// Every call of format or formatWithTool ends with this signal (success, failure, cancellation or no formatter);
    /// changed tells whether a formatted text was applied.
    void formattingFinished(bool changed);

private:
    class Formatting;
    class Completion;
    void setupCompletion();
    void setupSignatureHelp();
    void requestSignatureHelp(const QString& triggerCharacter);
    void onSignatureTyped(const QString& text);
    void chooseCodeAction(const QList<CodeActionEntry>& actions);
    void attach(LspClient* client);
    void openDocument();
    void closeDocument();
    void endSession();
    void onChanged(const DocumentChange& change);
    void onReset();
    void onSaved(const QString& path);
    void onHover(int position, const QPoint& globalPos);
    // pytest fixture 參數之外，跳到定義與說明都問語言伺服器（PytestFixtureAssist）
    // Apart from pytest fixture parameters, definitions and documentation come from the language server.
    void definitionFromServer(int position);
    void hoverFromServer(int position, const QPoint& globalPos, quint64 serial);
    bool ready() const;
    /// 這份文件的檢查伺服器連結；分割檢視用主要編輯器的 / The document's linter link; a split view uses the primary's.
    LinterLsp* linter() const;
    /// 已開啟這份文件且提供某功能的附加伺服器 / The additional servers that have this document open and offer a feature.
    QList<QPointer<LspClient>> extraClients(const QString& provider) const;
    /// 整份排版用的伺服器：指定排版的附加伺服器優先，否則主要伺服器；都不行時為空指標。
    /// The server that formats whole documents: the designated additional server first, else the primary; null when
    /// neither can.
    LspClient* formattingClient() const;
    /// 主要伺服器沒有 hover 內容時改問附加伺服器 / Ask the additional servers when the primary has no hover text.
    void showExtraHover(int position, const QPoint& globalPos, quint64 serial);
    QJsonObject documentId() const;
    QJsonObject positionParams(int position) const;

    CodeEditor* editor_;
    LspManager* manager_;
    QMetaObject::Connection diagnosticsLink_;
    QPointer<LspClient> client_;
    QPointer<EditorLsp> owner_;
    QString openedPath_;
    bool opened_ = false;
    int version_ = 0;
    quint64 generation_ = 0;
    QPointer<Formatting> formatting_;
    Completion* completion_ = nullptr;
    int hoverRequest_ = -1;
    /// 每次 hover 加一，舊的回覆不會蓋掉新的 / Bumped on every hover, so a late answer never replaces a newer one.
    quint64 hoverSerial_ = 0;
    SignatureHelpPopup* signaturePopup_ = nullptr;
    QTimer* signatureTimer_ = nullptr;
    int signatureRequest_ = -1;
};

}  // namespace je
