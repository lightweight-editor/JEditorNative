#pragma once

#include "core/AssistantBackends.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// JEditor 的 OpenAI 相容提供者：任何提供 /chat/completions 的服務（OpenAI、Azure 以外的相容服務、Ollama、
/// llama.cpp server、LM Studio、vLLM），一樣經 curl 串流，編輯器不載入網路模組。
/// JEditor's OpenAI-compatible provider: any service with /chat/completions (OpenAI and compatible services,
/// Ollama, llama.cpp server, LM Studio, vLLM), streamed through curl, so the editor loads no network module.
inline constexpr char kAssistantOpenAiBackend[] = "openai";
/// curl 子程序讀金鑰的環境變數；金鑰不進命令列或設定 / The variable the curl child reads the key from; the key never
/// reaches a command line or the settings.
inline constexpr char kOpenAiCredentialVariable[] = "JE_OPENAI_CREDENTIAL";
/// 使用者自己的金鑰來源 / Where the user's key comes from.
inline constexpr char kOpenAiKeyEnvironment[] = "OPENAI_API_KEY";

struct OpenAiEndpoint {
    /// 例如 https://api.openai.com/v1 或 http://localhost:11434/v1 / For example https://api.openai.com/v1 or
    /// http://localhost:11434/v1.
    QString baseUrl;
    QString model;
};
OpenAiEndpoint savedOpenAiEndpoint();
void saveOpenAiEndpoint(const OpenAiEndpoint& endpoint);

/// base URL 加上 /chat/completions；不是 http 或 https、或有帳密時回傳空字串。
/// The base URL plus /chat/completions; empty for anything but http or https, or a URL with credentials in it.
QString openAiChatUrl(const QString& baseUrl);
/// 金鑰只送給 https 端點；本機的 http 伺服器不需要也不會拿到 / The key goes to https endpoints only; a local http
/// server neither needs nor gets it.
bool openAiSendsKey(const QString& url);

/// 串流的 chat completions 請求：系統提示、先前的問答，再加上這次的問題。
/// A streaming chat completions request: the system prompt, the earlier exchanges, then this question.
QByteArray openAiRequestBody(const QString& model, const QString& system, const QList<CliExchange>& earlier, const QString& prompt);
QStringList openAiCurlArguments(const QString& url, bool withKey);

/// 逐段解析 `data:` 行，取出文字增量；結尾的 [DONE] 表示完整。
/// Parses `data:` lines incrementally and takes out the text deltas; the closing [DONE] marks a complete answer.
class OpenAiStream {
public:
    void feed(const QByteArray& bytes);
    QString takeText();
    /// 串流結束時呼叫；沒有任何 data 行時，嘗試把內容當成錯誤 JSON / Call at the end; without any data line the
    /// body is read as an error JSON.
    void finish();

    bool complete() const { return complete_; }
    QString error() const { return error_; }
    QString finishReason() const { return finishReason_; }

private:
    void line(const QByteArray& data);

    QByteArray buffer_;
    QByteArray raw_;
    QString pendingText_;
    QString error_;
    QString finishReason_;
    bool sawData_ = false;
    bool complete_ = false;
};

}  // namespace je
