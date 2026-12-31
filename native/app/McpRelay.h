#pragma once

#include "core/McpProtocol.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QLocalServer>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>

class QLocalSocket;

namespace je {

/// `JEditorMcp --stdio`：AI 用戶端啟動的那一端。它依資料夾找到開著那個專案的視窗，工具呼叫經由只有目前使用者能用的具名管道
/// （其他平台為 Unix socket）轉過去。編輯器重啟後，下一次呼叫會自己重新連上。
/// `JEditorMcp --stdio`: the end that an AI client starts. It finds the window that has the folder's project open and passes
/// tool calls on through a named pipe (a Unix socket elsewhere) that only the current user can use. After the editor restarts,
/// the next call connects again by itself.
class McpRelay final : public QObject {
public:
    McpRelay(QString folder, bool mayStartEditor);

    bool listen();
    /// 用戶端送來的一行 JSON-RPC / One line of JSON-RPC from the client.
    void receive(const QByteArray& line);

private:
    void handle(const QJsonValue& message);
    void connectThen(bool mayStart, std::function<void()> ready);
    void attempt();
    bool startEditor();
    void settle();
    void accept();
    void readEditor();
    void editorLeft();
    QString missingWindow() const;

    QString folder_;
    QString pipe_;
    bool mayStartEditor_;
    QLocalServer server_;
    QPointer<QLocalSocket> editor_;
    McpAccess access_ = McpAccess::Read;
    /// 編輯器已經說出權限，可以轉送呼叫 / The editor has stated the access level, so calls can be passed on.
    bool ready_ = false;
    QHash<qint64, QJsonValue> pending_;
    qint64 nextCall_ = 1;

    QList<std::function<void()>> waiting_;
    bool connecting_ = false;
    bool startWanted_ = false;
    bool startedEditor_ = false;
    QElapsedTimer sinceStart_;
    // 有結果就停掉：留著的話，會把下一次連線提早當成失敗 / Stopped once there is a result, or they would make the next attempt fail early.
    QTimer joinTimer_;
    QTimer retryTimer_;
};

}  // namespace je
