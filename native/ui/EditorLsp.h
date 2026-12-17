#pragma once

#include "core/LspTypes.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class QCompleter;
class QStandardItemModel;
class QTimer;
class QModelIndex;

namespace je {

class CodeEditor;
class LspClient;
class LspManager;
struct DocumentChange;

/// 把一個 CodeEditor 接上語言伺服器：同步內容、補全、說明、跳到定義、找使用處、重新命名、排版。
/// Connects one CodeEditor to its language server: document sync, completion, documentation,
/// go to definition, find usages, rename and formatting.
class EditorLsp : public QObject {
    Q_OBJECT

public:
    EditorLsp(CodeEditor* editor, LspManager* manager);
    ~EditorLsp() override;

    void requestCompletion(bool explicitRequest, const QString& triggerCharacter = {});
    void showDocumentation();
    void goToDefinition(int position);
    void findUsages();
    void rename();
    void format();
    void requestSymbols(std::function<void(const QList<SymbolEntry>&)> handler);
    /// 伺服器已就緒且能列出符號 / Whether the server is ready and can list symbols.
    bool canListSymbols() const;

signals:
    void locationRequested(const QString& path, const je::LspPosition& position);
    void usagesFound(const QString& title, const QList<je::LspLocation>& locations);
    void workspaceEditRequested(const QHash<QString, QList<je::LspTextEdit>>& edits);
    void message(const QString& text);

private:
    void attach(LspClient* client);
    void openDocument();
    void closeDocument();
    void onChanged(const DocumentChange& change);
    void onReset();
    void onSaved(const QString& path);
    void onTyped(const QString& text);
    void onHover(int position, const QPoint& globalPos);
    void showCompletions(const QList<CompletionEntry>& entries);
    void updateCompletionPrefix();
    void insertCompletion(const QModelIndex& index);
    void formatWithRuff();
    bool ready() const;
    QJsonObject documentId() const;
    QJsonObject positionParams(int position) const;

    CodeEditor* editor_;
    LspManager* manager_;
    QPointer<LspClient> client_;
    QString openedPath_;
    bool opened_ = false;
    int version_ = 0;
    QCompleter* completer_;
    QStandardItemModel* model_;
    QList<CompletionEntry> entries_;
    int completionStart_ = -1;
    int completionRequest_ = -1;
    int hoverRequest_ = -1;
    QTimer* autoCompleteTimer_;
};

}  // namespace je
