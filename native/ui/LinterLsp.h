#pragma once

#include "core/LspFeatures.h"
#include "core/LspTypes.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

namespace je {

class CodeEditor;
class LspClient;
class LspManager;
struct DocumentChange;

/// 把一個編輯器接上它語言的所有附加伺服器（Python 的 ruff server、JavaScript 的 ESLint 與 Tailwind…）：
/// 在每個伺服器同步文件內容，並提供它們的快速修正、整理 import、補全、hover 與指定的排版。診斷由 LspManager
/// 和主要伺服器的合併。
/// Connects one editor to every additional server of its language (ruff server for Python, ESLint and Tailwind for
/// JavaScript…): it keeps the document in sync on each and offers their quick fixes, import organising,
/// completions, hover and the designated formatting. Diagnostics are merged with the primary server's by LspManager.
class LinterLsp : public QObject {
    Q_OBJECT

public:
    LinterLsp(CodeEditor* editor, LspManager* manager);
    ~LinterLsp() override;

    /// 至少一個附加伺服器已開啟這份文件 / At least one additional server has the document open.
    bool isReady() const;
    /// 各伺服器的修正依序串起來，每項標上來源 / Every server's fixes, in order, each marked with its server.
    /// 見 EditorLsp::resendText / See EditorLsp::resendText.
    int resendText(const LspClient* client);
    void requestCodeActions(const LspRange& range, const QJsonArray& diagnostics,
                            std::function<void(const QList<CodeActionEntry>&)> handler);
    /// 送回提出它的那個伺服器 / Goes back to the server that offered it.
    void applyCodeAction(const CodeActionEntry& action);
    /// 第一個給得出 source.organizeImports 的伺服器；都沒有時 handler 收到空的編輯
    /// The first server with a source.organizeImports; an empty edit when none has one.
    void requestOrganizeImports(std::function<void(const QHash<QString, QList<LspTextEdit>>&)> handler);
    /// 已開啟文件且提供某功能的伺服器，依序 / The servers that have the document open and offer a feature, in order.
    QList<QPointer<LspClient>> clientsWith(const QString& provider) const;
    /// 指定負責排版、已就緒的附加伺服器；沒有時回傳空指標 / The ready additional server designated to format, or null.
    LspClient* formattingClient() const;

signals:
    void workspaceEditRequested(const QHash<QString, QList<je::LspTextEdit>>& edits);

private:
    struct Attachment {
        QString id;
        QPointer<LspClient> client;
        bool formatting = false;
        bool opened = false;
        int version = 0;
    };

    void sync();
    void attach(const QString& id, LspClient* client, bool formatting);
    Attachment* find(const LspClient* client);
    const Attachment* findById(const QString& id) const;
    void openDocument(Attachment& attachment);
    void closeDocuments();
    void onChanged(const DocumentChange& change);
    void onSaved(const QString& path);
    void sendFullText();
    void sendFullText(Attachment& attachment);
    void organizeFrom(qsizetype index, std::function<void(const QHash<QString, QList<LspTextEdit>>&)> handler);
    void resolveEdit(LspClient* client, const CodeActionEntry& action,
                     const std::function<void(const QHash<QString, QList<LspTextEdit>>&)>& handler);
    QJsonObject documentId() const;
    bool readyFor(const Attachment& attachment, const QString& provider) const;

    CodeEditor* editor_;
    LspManager* manager_;
    QList<Attachment> attachments_;
    QString openedPath_;
};

}  // namespace je
