#pragma once

#include <QJsonObject>
#include <QObject>
#include <QPointer>

#include <functional>

class QProcess;

namespace je {

/// 啟動與停止 JEditorMcp 輔助程式，並把它轉來的工具呼叫交給編輯器回答。權杖每次啟動重新產生，只放在記憶體。
/// Starts and stops the JEditorMcp helper and hands the tool calls it forwards to the editor. The token is
/// made anew at each start and kept in memory only.
class McpBridge final : public QObject {
    Q_OBJECT

public:
    using Reply = std::function<void(const QJsonObject& result)>;
    using Tool = std::function<void(const QString& name, const QJsonObject& arguments, Reply reply)>;

    McpBridge(Tool tool, QObject* parent = nullptr);
    ~McpBridge() override;

    bool running() const { return port_ != 0; }
    void start(quint16 port);
    void stop();
    /// 給 MCP 用戶端的設定（JSON 與 claude mcp add 指令）/ The client configuration: JSON and a claude mcp add command.
    QString clientConfiguration() const;

    /// 在編輯器旁找輔助程式 / Find a helper program beside the editor.
    static QString helperPath(const QString& program = QStringLiteral("JEditorMcp.exe"));

signals:
    void stateChanged();
    void failed(const QString& message);

private:
    void readOutput();
    void handle(const QJsonObject& message);

    Tool tool_;
    QPointer<QProcess> process_;
    QByteArray buffer_;
    QByteArray token_;
    quint16 port_ = 0;
};

}  // namespace je
