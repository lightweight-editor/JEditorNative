#include "core/OpenAiChat.h"

#include "core/Settings.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

namespace je {

namespace {

constexpr char kBaseUrlKey[] = "assistant/openai/baseUrl";
constexpr char kModelKey[] = "assistant/openai/model";
constexpr char kDefaultBaseUrl[] = "https://api.openai.com/v1";
constexpr char kDefaultModel[] = "gpt-4o-mini";
constexpr qsizetype kMaxBuffer = 4 * 1024 * 1024;
constexpr qsizetype kMaxErrorChars = 400;
constexpr qsizetype kMaxErrorBody = 64 * 1024;

QString errorText(const QJsonObject& object) {
    const QJsonValue error = object.value(QStringLiteral("error"));
    const QString text = error.isObject() ? error.toObject().value(QStringLiteral("message")).toString() : error.toString();
    return text.left(kMaxErrorChars);
}

}  // namespace

OpenAiEndpoint savedOpenAiEndpoint() {
    const auto settings = openSettings();
    return {settings->value(QLatin1StringView(kBaseUrlKey), QLatin1StringView(kDefaultBaseUrl)).toString().trimmed(),
            settings->value(QLatin1StringView(kModelKey), QLatin1StringView(kDefaultModel)).toString().trimmed()};
}

void saveOpenAiEndpoint(const OpenAiEndpoint& endpoint) {
    const auto settings = openSettings();
    settings->setValue(QLatin1StringView(kBaseUrlKey), endpoint.baseUrl.trimmed());
    settings->setValue(QLatin1StringView(kModelKey), endpoint.model.trimmed());
}

QString openAiChatUrl(const QString& baseUrl) {
    QString base = baseUrl.trimmed();
    while (base.endsWith(u'/')) {
        base.chop(1);
    }
    const QUrl url(base, QUrl::StrictMode);
    const QString scheme = url.scheme().toLower();
    if (!url.isValid() || url.host().isEmpty() || (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        || !url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment()) {
        return {};
    }
    return base + QStringLiteral("/chat/completions");
}

bool openAiSendsKey(const QString& url) {
    return QUrl(url).scheme().toLower() == QLatin1String("https");
}

QByteArray openAiRequestBody(const QString& model, const QString& system, const QList<CliExchange>& earlier, const QString& prompt) {
    QJsonArray messages{QJsonObject{{"role", "system"}, {"content", system}}};
    for (const CliExchange& exchange : earlier) {
        messages.append(QJsonObject{{"role", "user"}, {"content", exchange.question}});
        messages.append(QJsonObject{{"role", "assistant"}, {"content", exchange.answer}});
    }
    messages.append(QJsonObject{{"role", "user"}, {"content", prompt}});
    const QJsonObject body{{"model", model}, {"stream", true}, {"messages", messages}};
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}

QStringList openAiCurlArguments(const QString& url, bool withKey) {
    QStringList arguments{QStringLiteral("--silent"), QStringLiteral("--show-error"), QStringLiteral("--no-buffer")};
    if (withKey) {
        const QString variable = QLatin1String(kOpenAiCredentialVariable);
        arguments << QStringLiteral("--variable") << QStringLiteral("%") + variable << QStringLiteral("--expand-header")
                  << QStringLiteral("Authorization: Bearer {{%1}}").arg(variable);
    }
    arguments << QStringLiteral("--header") << QStringLiteral("content-type: application/json") << QStringLiteral("--data-binary")
              << QStringLiteral("@-") << url;
    return arguments;
}

void OpenAiStream::feed(const QByteArray& bytes) {
    // 還沒有 data 行時留下開頭，結束時可能要當成錯誤 JSON 讀 / Before any data line the start is kept, as it may
    // have to be read as an error JSON at the end.
    if (!sawData_ && raw_.size() < kMaxErrorBody) {
        raw_ += bytes.left(kMaxErrorBody - raw_.size());
    }
    buffer_ += bytes;
    if (buffer_.size() > kMaxBuffer) {
        error_ = QStringLiteral("The response was too large.");
        buffer_.clear();
        return;
    }
    qsizetype end = -1;
    while ((end = buffer_.indexOf('\n')) >= 0) {
        const QByteArray text = buffer_.left(end).trimmed();
        buffer_.remove(0, end + 1);
        if (text.startsWith("data:")) {
            line(text.mid(qsizetype(5)).trimmed());
        }
    }
}

void OpenAiStream::line(const QByteArray& data) {
    sawData_ = true;
    if (data == "[DONE]") {
        complete_ = true;
        return;
    }
    const QJsonObject object = QJsonDocument::fromJson(data).object();
    if (object.contains(QStringLiteral("error"))) {
        error_ = errorText(object);
        return;
    }
    const QJsonArray choices = object.value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty()) {
        return;
    }
    const QJsonObject choice = choices.at(0).toObject();
    pendingText_ += choice.value(QStringLiteral("delta")).toObject().value(QStringLiteral("content")).toString();
    if (const QString reason = choice.value(QStringLiteral("finish_reason")).toString(); !reason.isEmpty()) {
        finishReason_ = reason;
    }
}

QString OpenAiStream::takeText() {
    return std::exchange(pendingText_, {});
}

void OpenAiStream::finish() {
    feed("\n");
    if (!sawData_ && error_.isEmpty()) {
        // 不是串流：多半是 {"error": …} 或伺服器的錯誤頁 / Not a stream: usually {"error": …} or a server error page.
        const QJsonObject object = QJsonDocument::fromJson(raw_.trimmed()).object();
        const QString text = errorText(object);
        error_ = text.isEmpty() ? QStringLiteral("The server gave no answer.") : text;
    } else if (error_.isEmpty() && !complete_ && finishReason_.isEmpty()) {
        error_ = QStringLiteral("The answer ended early.");
    }
    buffer_.clear();
    raw_.clear();
}

}  // namespace je
