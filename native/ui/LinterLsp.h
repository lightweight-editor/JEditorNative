#pragma once

#include "core/LspFeatures.h"
#include "core/LspTypes.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

namespace je {

class CodeEditor;
class LspClient;
class LspManager;
struct DocumentChange;

/// 把一個編輯器接上第二個、只負責檢查的語言伺服器（Python 用 ruff server）：同步文件內容、
/// 提供它的快速修正與整理 import。診斷由 LspManager 和主要伺服器的合併。
/// Connects one editor to a second, linting-only language server (ruff server for Python): it keeps
/// the document in sync and offers that server's quick fixes and import organising. Diagnostics are
/// merged with the primary server's by LspManager.
class LinterLsp : public QObject {
    Q_OBJECT

public:
    LinterLsp(CodeEditor* editor, LspManager* manager);
    ~LinterLsp() override;

    bool isReady() const;
    void requestCodeActions(const LspRange& range, const QJsonArray& diagnostics,
                            std::function<void(const QList<CodeActionEntry>&)> handler);
    void applyCodeAction(const CodeActionEntry& action);
    /// 伺服器的 source.organizeImports；沒有時 handler 收到空的編輯 / The server's source.organizeImports.
    void requestOrganizeImports(std::function<void(const QHash<QString, QList<LspTextEdit>>&)> handler);

signals:
    void workspaceEditRequested(const QHash<QString, QList<je::LspTextEdit>>& edits);

private:
    void attach(LspClient* client);
    void openDocument();
    void closeDocument();
    void onChanged(const DocumentChange& change);
    void onSaved(const QString& path);
    void sendFullText();
    void resolveEdit(const CodeActionEntry& action, const std::function<void(const QHash<QString, QList<LspTextEdit>>&)>& handler);
    QJsonObject documentId() const;

    CodeEditor* editor_;
    LspManager* manager_;
    QPointer<LspClient> client_;
    QString openedPath_;
    bool opened_ = false;
    int version_ = 0;
};

}  // namespace je
