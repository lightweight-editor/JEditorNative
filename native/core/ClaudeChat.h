#pragma once

#include <QByteArray>
#include <QHash>
#include <QSet>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

inline constexpr char kClaudeModel[] = "claude-opus-5-5";
inline constexpr int kClaudeMaxTokens = 64000;
/// curl 子程序讀取憑證的環境變數名稱；憑證不進命令列 / The environment variable the curl child reads the credential from.
inline constexpr char kClaudeCredentialVariable[] = "JE_CLAUDE_CREDENTIAL";

struct ChatTurn {
    QString role;
    /// 原樣保留的內容區塊（含 thinking 的簽章），下一輪要原封不動送回
    /// Content blocks kept as received, thinking signatures included, to send back unchanged next turn.
    QJsonArray content;
};

/// Messages API 串流請求：claude-opus-5-5、自適應思考（預設）、effort high、自動快取前綴、伺服器端拒答備援。
/// A streaming Messages API request: claude-opus-5-5, adaptive thinking (the default), effort high, automatic
/// prefix caching and server-side refusal fallbacks.
/// tools 不是空的時加入工具定義（代理模式）/ A non-empty tools adds the tool definitions (agent mode).
QByteArray claudeRequestBody(const QString& system, const QList<ChatTurn>& history, const QString& effort = QStringLiteral("high"),
                             int maxTokens = kClaudeMaxTokens, const QJsonArray& tools = {});
/// bearer 為真時用 Authorization: Bearer（ant 登入或 ANTHROPIC_AUTH_TOKEN），否則用 x-api-key。
/// With bearer set, send Authorization: Bearer (an ant sign-in or ANTHROPIC_AUTH_TOKEN); otherwise x-api-key.
QStringList claudeCurlArguments(bool bearer);

/// 逐段解析 SSE，把內容區塊組回來。文字增量另外交出，讓畫面即時顯示。
/// Parses SSE incrementally and rebuilds the content blocks. Text deltas are handed out separately for live display.
class ClaudeStream {
public:
    void feed(const QByteArray& bytes);
    /// 取出上次以來新增的文字 / Take the text added since the last call.
    QString takeText();
    /// 串流結束時呼叫；沒有任何 SSE 事件時，嘗試把內容當成錯誤 JSON 解讀。
    /// Call at the end of the stream. Without any SSE event the body is read as an error JSON.
    void finish();

    bool complete() const { return complete_; }
    QString error() const { return error_; }
    QString stopReason() const { return stopReason_; }
    QJsonArray content() const;
    /// 工具輸入串流不完整或不是 JSON 物件時為假；這種呼叫不能執行 / False when a tool's streamed input is incomplete or not a
    /// JSON object; such a call must not run.
    bool toolInputValid(const QString& toolUseId) const { return !invalidTools_.contains(toolUseId); }

private:
    void event(const QByteArray& name, const QJsonObject& data);
    void delta(const QJsonObject& data);
    void finishTool(int index);

    QByteArray buffer_;
    QList<QJsonObject> blocks_;
    QHash<int, QString> partialJson_;
    QSet<QString> invalidTools_;
    QString pendingText_;
    QString error_;
    QString stopReason_;
    bool sawEvent_ = false;
    bool complete_ = false;
};

}  // namespace je
