#include "core/ClaudeChat.h"

#include "core/ClaudeModels.h"

#include <QJsonDocument>

namespace je {

namespace {

constexpr qsizetype kMaxBuffer = 8 * 1024 * 1024;
constexpr char kApiVersion[] = "2026-10-21";
constexpr char kFallbackBeta[] = "server-side-fallback-2026-07-01";

QJsonObject parse(const QByteArray& json) {
    return QJsonDocument::fromJson(json).object();
}

QString blockType(const QJsonValue& block) {
    return block.toObject().value("type").toString();
}

bool isThinking(const QString& type) {
    return type == QLatin1String("thinking") || type == QLatin1String("redacted_thinking");
}

}  // namespace

QByteArray claudeRequestBody(const ClaudeRequest& request, const QList<ChatTurn>& history) {
    QJsonArray messages;
    for (const ChatTurn& turn : history) {
        messages.append(QJsonObject{{"role", turn.role}, {"content", turn.content}});
    }
    QJsonObject body{{"model", request.model},
                     {"max_tokens", request.maxTokens},
                     {"stream", true},
                     {"system", request.system},
                     {"cache_control", QJsonObject{{"type", "ephemeral"}}},
                     {"output_config", QJsonObject{{"effort", request.effort}}},
                     {"messages", messages}};
    if (claudeModelHasFallbacks(request.model)) {
        // 拒答時由伺服器依類別改用適合的模型重跑，免得自己決定備援順序
        // On a refusal the server reruns on a model chosen by category, so no fallback order is kept here.
        body.insert("fallbacks", "default");
    }
    if (!request.tools.isEmpty()) {
        body.insert("tools", request.tools);
    }
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}

QJsonArray replayableContent(const QJsonArray& content) {
    qsizetype boundary = -1;
    for (qsizetype i = 0; i < content.size(); ++i) {
        if (blockType(content.at(i)) == QLatin1String("fallback")) {
            boundary = i;
        }
    }
    QJsonArray kept;
    for (qsizetype i = 0; i < content.size(); ++i) {
        const QString type = blockType(content.at(i));
        // fallback 區塊要留在原位，伺服器靠它的位置檢查前後的思考 / The fallback block stays in place: the server uses its
        // position to check the thinking around it.
        if (i > boundary || type == QLatin1String("text") || type == QLatin1String("fallback")) {
            kept.append(content.at(i));
        }
    }
    return kept;
}

QList<ChatTurn> withoutThinking(const QList<ChatTurn>& history) {
    QList<ChatTurn> turns;
    for (const ChatTurn& turn : history) {
        QJsonArray kept;
        for (const QJsonValue& block : turn.content) {
            if (!isThinking(blockType(block))) {
                kept.append(block);
            }
        }
        // 只有思考的回答拿掉後會變成空訊息，API 不收 / An answer of thinking alone would become an empty message, which
        // the API refuses.
        if (!kept.isEmpty()) {
            turns.append({turn.role, kept});
        }
    }
    return turns;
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
    } else if (type == QLatin1String("content_block_stop")) {
        finishTool(data.value("index").toInt(-1));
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
    } else if (kind == QLatin1String("input_json_delta")) {
        partialJson_[index] += change.value("partial_json").toString();
    } else if (kind == QLatin1String("signature_delta")) {
        block.insert("signature", change.value("signature").toString());
    }
}

// 工具輸入是逐段送來的 JSON；結束時才解析，失敗就記下來不執行
// A tool's input arrives as JSON fragments, parsed when the block ends; a failure is recorded so the call never runs.
void ClaudeStream::finishTool(int index) {
    if (index < 0 || index >= blocks_.size() || blocks_[index].value("type").toString() != QLatin1String("tool_use")) {
        return;
    }
    QJsonObject& block = blocks_[index];
    const QString json = partialJson_.take(index);
    QJsonParseError error{};
    const QJsonDocument parsed = QJsonDocument::fromJson(json.isEmpty() ? QByteArrayLiteral("{}") : json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !parsed.isObject()) {
        invalidTools_.insert(block.value("id").toString());
        return;
    }
    block.insert("input", parsed.object());
}

void ClaudeStream::finish() {
    if (!sawEvent_ && error_.isEmpty()) {
        const QJsonObject body = parse(buffer_.trimmed());
        error_ = body.value("error").toObject().value("message").toString(QStringLiteral("No response from the API."));
    } else if (!complete_ && error_.isEmpty()) {
        error_ = QStringLiteral("The response ended early.");
    }
    // 沒收到結束事件的工具呼叫一律視為不完整 / A tool call without its stop event counts as incomplete.
    for (auto it = partialJson_.cbegin(); it != partialJson_.cend(); ++it) {
        invalidTools_.insert(blocks_.value(it.key()).value("id").toString());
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
