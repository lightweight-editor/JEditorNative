#include "core/ClaudeChat.h"

#include <QJsonDocument>

namespace je {

namespace {

constexpr int kMaxOutputTokens = 64000;
constexpr qsizetype kMaxBuffer = 8 * 1024 * 1024;
constexpr char kApiVersion[] = "2026-10-21";
constexpr char kFallbackBeta[] = "server-side-fallback-2026-07-01";

QJsonObject parse(const QByteArray& json) {
    return QJsonDocument::fromJson(json).object();
}

}  // namespace

QByteArray claudeRequestBody(const QString& system, const QList<ChatTurn>& history) {
    QJsonArray messages;
    for (const ChatTurn& turn : history) {
        messages.append(QJsonObject{{"role", turn.role}, {"content", turn.content}});
    }
    // 拒答時由伺服器依類別改用適合的模型重跑，免得自己維護模型清單
    // On a refusal the server reruns on a model chosen by category, so no model list is maintained here.
    const QJsonObject body{{"model", QLatin1String(kClaudeModel)},
                           {"max_tokens", kMaxOutputTokens},
                           {"stream", true},
                           {"system", system},
                           {"cache_control", QJsonObject{{"type", "ephemeral"}}},
                           {"output_config", QJsonObject{{"effort", "high"}}},
                           {"fallbacks", "default"},
                           {"messages", messages}};
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}

QStringList claudeCurlArguments(bool bearer) {
    const QString variable = QLatin1String(kClaudeCredentialVariable);
    const QString credential = bearer ? QStringLiteral("Authorization: Bearer {{%1}}").arg(variable)
                                      : QStringLiteral("x-api-key: {{%1}}").arg(variable);
    return {QStringLiteral("--silent"), QStringLiteral("--show-error"), QStringLiteral("--no-buffer"),
            QStringLiteral("--variable"), QStringLiteral("%") + variable,
            QStringLiteral("--expand-header"), credential,
            QStringLiteral("--header"), QStringLiteral("anthropic-version: ") + QLatin1String(kApiVersion),
            QStringLiteral("--header"), QStringLiteral("anthropic-beta: ") + QLatin1String(kFallbackBeta),
            QStringLiteral("--header"), QStringLiteral("content-type: application/json"),
            QStringLiteral("--data-binary"), QStringLiteral("@-"),
            QStringLiteral("https://api.anthropic.com/v1/messages")};
}

void ClaudeStream::feed(const QByteArray& bytes) {
    buffer_ += bytes;
    if (buffer_.size() > kMaxBuffer) {
        error_ = QStringLiteral("The response was too large.");
        buffer_.clear();
        return;
    }
    buffer_.replace("\r\n", "\n");
    qsizetype end = -1;
    while ((end = buffer_.indexOf("\n\n")) >= 0) {
        const QByteArray chunk = buffer_.left(end);
        buffer_.remove(0, end + 2);
        QByteArray name;
        QByteArray data;
        for (const QByteArray& line : chunk.split('\n')) {
            if (line.startsWith("event:")) {
                name = line.mid(6).trimmed();
            } else if (line.startsWith("data:")) {
                data += line.mid(5).trimmed();
            }
        }
        if (!data.isEmpty()) {
            sawEvent_ = true;
            event(name, parse(data));
        }
    }
}

void ClaudeStream::event(const QByteArray& name, const QJsonObject& data) {
    const QString type = data.value("type").toString(QString::fromLatin1(name));
    if (type == QLatin1String("content_block_start")) {
        blocks_.append(data.value("content_block").toObject());
    } else if (type == QLatin1String("content_block_delta")) {
        delta(data);
    } else if (type == QLatin1String("message_delta")) {
        stopReason_ = data.value("delta").toObject().value("stop_reason").toString(stopReason_);
    } else if (type == QLatin1String("message_stop")) {
        complete_ = true;
    } else if (type == QLatin1String("error")) {
        error_ = data.value("error").toObject().value("message").toString(QStringLiteral("The API returned an error."));
    }
}

void ClaudeStream::delta(const QJsonObject& data) {
    const int index = data.value("index").toInt(-1);
    if (index < 0 || index >= blocks_.size()) {
        return;
    }
    QJsonObject& block = blocks_[index];
    const QJsonObject change = data.value("delta").toObject();
    const QString kind = change.value("type").toString();
    if (kind == QLatin1String("text_delta")) {
        const QString text = change.value("text").toString();
        block.insert("text", block.value("text").toString() + text);
        pendingText_ += text;
    } else if (kind == QLatin1String("thinking_delta")) {
        block.insert("thinking", block.value("thinking").toString() + change.value("thinking").toString());
    } else if (kind == QLatin1String("signature_delta")) {
        block.insert("signature", change.value("signature").toString());
    }
}

void ClaudeStream::finish() {
    if (!sawEvent_ && error_.isEmpty()) {
        const QJsonObject body = parse(buffer_.trimmed());
        error_ = body.value("error").toObject().value("message").toString(QStringLiteral("No response from the API."));
    } else if (!complete_ && error_.isEmpty()) {
        error_ = QStringLiteral("The response ended early.");
    }
}

QString ClaudeStream::takeText() {
    return std::exchange(pendingText_, QString());
}

QJsonArray ClaudeStream::content() const {
    QJsonArray content;
    for (const QJsonObject& block : blocks_) {
        content.append(block);
    }
    return content;
}

}  // namespace je
