#pragma once

#include "core/McpProtocol.h"

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>

#include <functional>
#include <optional>

class QProcess;

namespace je {

/// 管理 JEditorMcp 輔助程式，並把它轉來的工具呼叫交給編輯器回答。有 AI 用戶端連上或開了 HTTP 時它才執行。
/// HTTP 的權杖每次啟動重新產生，只放在記憶體。
/// Manages the JEditorMcp helper and hands the tool calls it forwards to the editor. It runs only while an AI client is
/// connected or HTTP is on. The HTTP token is made anew at each start and kept in memory only.
class McpBridge final : public QObject {
    Q_OBJECT

public:
    using Reply = std::function<void(const QJsonObject& result)>;
    using Tool = std::function<void(const QString& name, const QJsonObject& arguments, Reply reply)>;

    /// helper 是空的就用編輯器旁的那一個 / An empty helper means the one beside the editor.
    explicit McpBridge(Tool tool, QObject* parent = nullptr, QString helper = {});
    ~McpBridge() override;

    /// 接上 AI 用戶端啟動的那個輔助程式 / Join the helper that an AI client started.
    void join(const QString& pipe);
    int clients() const { return clients_; }
    void setAccess(McpAccess access);
    /// 換專案時，用戶端要重新找它的視窗 / When the project changes, clients have to look for their window again.
    void dropClients();

    bool servesHttp() const { return port_ != 0; }
    void startHttp(quint16 port);
    void stopHttp();
    void stop();
    /// 給 HTTP 用戶端的設定（JSON 與 claude mcp add 指令），含這次的權杖 / The configuration for an HTTP client: JSON and a
    /// claude mcp add command, with this session's token.
    QString httpConfiguration() const;
    /// 只要設定一次的用戶端設定，不含任何秘密 / The client configuration that is set up once. It holds no secret.
    static QString clientConfiguration();

    /// 在編輯器旁找輔助程式 / Find a helper program beside the editor.
    static QString helperPath(const QString& program = QStringLiteral("JEditorMcp.exe"));

signals:
    void stateChanged();
    void failed(const QString& message);

private:
    void readOutput();
    void handle(const QJsonObject& message);
    bool ensureHelper();
    void helperEnded(bool unused);
    void send(const QJsonObject& message);
    void sendState();

    Tool tool_;
    QString helper_;
    QPointer<QProcess> process_;
    QByteArray buffer_;
    QByteArray token_;
    quint16 port_ = 0;
    int clients_ = 0;
    McpAccess access_ = McpAccess::Read;
    // 輔助程式還沒確認收到的要求；它剛好沒人用而結束時，要交給下一個
    // Requests that the helper has not confirmed yet. When it is just ending because nobody uses it, the next one gets them.
    QStringList joining_;
    std::optional<quint16> wantedPort_;
};

}  // namespace je
