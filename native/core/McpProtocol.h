#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace je {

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

McpDecision handleMcpMessage(const QJsonValue& message);
QJsonArray mcpTools();
QJsonObject mcpResult(const QJsonValue& id, const QJsonObject& result);
QJsonObject mcpError(const QJsonValue& id, int code, const QString& message);
/// 工具結果：一段文字內容 / A tool result with one text content block.
QJsonObject mcpTextResult(const QString& text, bool error = false);

/// 防 DNS 重新綁定：沒有 Origin，或 Origin 是本機才接受 / Against DNS rebinding: accept no Origin, or a local one.
bool allowedMcpOrigin(const QByteArray& origin);

}  // namespace je
