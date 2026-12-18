#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// 使用者自己在本機跑的模型伺服器（Ollama，或 llama.cpp server、LM Studio 等 OpenAI 相容的 /v1/completions），
/// 用來補完目前這一行。只允許本機位址，程式碼不會離開電腦。
/// A model server the user runs locally (Ollama, or an OpenAI-compatible /v1/completions such as the llama.cpp
/// server or LM Studio), used to complete the current line. Only loopback addresses are allowed, so code never leaves
/// the computer.
struct LocalModelConfig {
    enum class Kind { Ollama, OpenAiCompatible };
    static constexpr int kMaxTokens = 128;

    Kind kind = Kind::Ollama;
    QString url = QStringLiteral("http://127.0.0.1:11434");
    QString model;

    /// 空字串表示可以用；否則是問題說明 / Empty when usable; otherwise what is wrong.
    QString problem() const;
    QString endpoint() const;
};

/// 只接受 http(s)://localhost、127.0.0.1 或 [::1] / Only http(s) to localhost, 127.0.0.1 or [::1].
bool localModelUrlAllowed(const QString& url);
/// 用填空（FIM）的方式送出游標前後的程式碼，停在行尾 / Send the code before and after the caret as fill-in-the-middle,
/// stopping at the end of the line.
QByteArray localCompletionBody(const LocalModelConfig& config, const QString& before, const QString& after);
QStringList localCompletionCurlArguments(const LocalModelConfig& config);
/// 從回應取出補全文字；失敗時回傳空值並說明原因 / The completion from a response; nothing and a reason on failure.
std::optional<QString> parseLocalCompletion(const LocalModelConfig& config, const QByteArray& response, QString* error);

}  // namespace je
