#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <optional>

namespace je {

/// 使用者允許 AI 用戶端做到哪裡；每一級包含前一級 / How far the user lets AI clients go. Each level includes the one before.
enum class McpAccess {
    Off,
    Read,    ///< 讀取專案、診斷與結果 / Read the project, its problems and results.
    Run,     ///< 加上執行測試與偵錯，會執行專案的程式碼 / Also run tests and the debugger, which executes the project's code.
    Change,  ///< 加上修改檔案 / Also change files.
};

/// 查詢可以等多久；一次呼叫的上限是 60 秒 / How long a query may wait; one call may take 60 seconds.
inline constexpr int kMaxMcpWaitSeconds = 45;

QString mcpAccessName(McpAccess access);
/// 認不得的名稱當作唯讀 / An unknown name counts as read-only.
McpAccess mcpAccessFromName(const QString& name);
/// 工具需要哪一級；沒有這個工具時回傳空值 / The level a tool needs; nothing for an unknown tool.
std::optional<McpAccess> mcpToolAccess(const QString& name);
/// 權限不足時給代理看的說明 / What an agent is told when a tool is not allowed.
QString mcpRefusal(const QString& tool, McpAccess access);

/// MCP（Model Context Protocol）的 JSON-RPC 處理：初始化、ping 與工具清單在這裡回答，工具呼叫交給編輯器。
/// MCP (Model Context Protocol) JSON-RPC handling: initialize, ping and the tool list are answered here,
/// and tool calls are handed to the editor.
struct McpDecision {
    enum class Kind { Reply, Forward, Accepted };
    Kind kind = Kind::Reply;
    /// Reply：完整的 JSON-RPC 回應 / Reply: the complete JSON-RPC response.
    QJsonObject reply;
    /// Forward：要呼叫的工具與參數 / Forward: the tool to call and its arguments.
    QJsonValue id;
    QString tool;
    QJsonObject arguments;
};

/// access 只決定列出哪些工具；呼叫能不能執行由編輯器判斷，免得這裡的權限比使用者剛改的舊。
/// notifies：這個連線能收到「工具清單變了」的通知。
/// access decides only which tools are listed. Whether a call may run is up to the editor, as the level here can be older than
/// the one the user has just chosen. notifies: this connection can be told that the tool list changed.
McpDecision handleMcpMessage(const QJsonValue& message, McpAccess access, bool notifies = false);
/// 這一級能用的工具 / The tools available at this level.
QJsonArray mcpTools(McpAccess access);
QJsonObject mcpResult(const QJsonValue& id, const QJsonObject& result);
QJsonObject mcpError(const QJsonValue& id, int code, const QString& message);
/// 工具結果：一段文字內容 / A tool result with one text content block.
QJsonObject mcpTextResult(const QString& text, bool error = false);

/// 防 DNS 重新綁定：沒有 Origin，或 Origin 是本機才接受 / Against DNS rebinding: accept no Origin, or a local one.
bool allowedMcpOrigin(const QByteArray& origin);

}  // namespace je
