#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <optional>

namespace je {

/// AI 代理模式的工具：讀取類沿用 MCP 伺服器的 read_file、list_files、search_text，另有兩個要經使用者同意的編輯工具。
/// The AI agent's tools: the reading ones reuse the MCP server's read_file, list_files and search_text, plus two
/// editing tools that need the user's approval.
inline constexpr char kAgentEditTool[] = "edit_file";
inline constexpr char kAgentCreateTool[] = "create_file";
inline constexpr int kMaxAgentRounds = 30;

/// Messages API 的工具定義；串流請求所以開啟 eager_input_streaming / Messages API tool definitions, with eager input
/// streaming since requests stream.
QJsonArray agentToolDefinitions();
bool agentToolEdits(const QString& name);

/// 依結構檢查工具輸入：未知工具、缺少或型別錯誤的欄位都回傳錯誤訊息；沒問題時回傳空字串。
/// Check a tool input against its schema: an unknown tool or a missing or mistyped field returns an error
/// message; a valid input returns an empty string.
QString validateAgentInput(const QString& name, const QJsonObject& input);

/// 把 old_text 換成 new_text；old_text 必須剛好出現一次 / Replace old_text with new_text; old_text must occur exactly once.
std::optional<QString> applyAgentEdit(const QString& text, const QString& oldText, const QString& newText, QString* error);

/// 代理只能寫專案內、不是隱藏的路徑，也不能經由連結跑到專案外。會讀磁碟。
/// An agent may only write paths inside the project that are not hidden and do not lead outside through a link. Reads the disk.
bool agentMayWrite(const QString& root, const QString& path);

QJsonObject agentToolResult(const QString& toolUseId, const QString& text, bool isError);

}  // namespace je
