#include "core/LocalModel.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>

namespace je {

namespace {

constexpr double kTemperature = 0.2;
constexpr int kTimeoutSeconds = 60;
constexpr qsizetype kMaxErrorChars = 300;

}  // namespace

bool localModelUrlAllowed(const QString& url) {
    const QUrl parsed(url, QUrl::StrictMode);
    if (!parsed.isValid() || (parsed.scheme() != QLatin1String("http") && parsed.scheme() != QLatin1String("https"))
        || !parsed.userInfo().isEmpty() || parsed.hasQuery() || parsed.hasFragment()) {
        return false;
    }
    // 不用 QHostAddress（屬於 QtNetwork，編輯器不載入）：只認 localhost、127.0.0.0/8 與 ::1
    // No QHostAddress (it belongs to QtNetwork, which the editor never loads): only localhost, 127.0.0.0/8 and ::1.
    static const QRegularExpression loopback(QStringLiteral(R"(\A127(?:\.(?:25[0-5]|2[0-4]\d|1?\d?\d)){3}\z)"));
    const QString host = parsed.host().toLower();
    return host == QLatin1String("localhost") || host == QLatin1String("::1") || loopback.match(host).hasMatch();
}

QString LocalModelConfig::problem() const {
    if (!localModelUrlAllowed(url)) {
        return QStringLiteral("Use a local address such as http://127.0.0.1:11434.");
    }
    if (model.trimmed().isEmpty()) {
        return QStringLiteral("Choose the model name, for example qwen2.5-coder:1.5b.");
    }
    return {};
}

QString LocalModelConfig::endpoint() const {
    QString base = url;
    while (base.endsWith(u'/')) {
        base.chop(1);
    }
    return base + (kind == Kind::Ollama ? QStringLiteral("/api/generate") : QStringLiteral("/v1/completions"));
}

QByteArray localCompletionBody(const LocalModelConfig& config, const QString& before, const QString& after) {
    const QJsonArray stop{QStringLiteral("\n")};
    QJsonObject body{{"model", config.model.trimmed()}, {"prompt", before}, {"suffix", after}, {"stream", false}};
    if (config.kind == LocalModelConfig::Kind::Ollama) {
        body.insert("options", QJsonObject{{"num_predict", LocalModelConfig::kMaxTokens}, {"temperature", kTemperature}, {"stop", stop}});
    } else {
        body.insert("max_tokens", LocalModelConfig::kMaxTokens);
        body.insert("temperature", kTemperature);
        body.insert("stop", stop);
    }
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}

QStringList localCompletionCurlArguments(const LocalModelConfig& config) {
    return {QStringLiteral("--silent"),        QStringLiteral("--show-error"),
            QStringLiteral("--max-time"),      QString::number(kTimeoutSeconds),
            QStringLiteral("--noproxy"),       QStringLiteral("*"),
            QStringLiteral("--header"),        QStringLiteral("content-type: application/json"),
            QStringLiteral("--data-binary"),   QStringLiteral("@-"),
            config.endpoint()};
}

std::optional<QString> parseLocalCompletion(const LocalModelConfig& config, const QByteArray& response, QString* error) {
    const QJsonObject object = QJsonDocument::fromJson(response).object();
    if (object.isEmpty()) {
        *error = QStringLiteral("The local model server did not answer. Is it running?");
        return {};
    }
    const QJsonValue failure = object.value("error");
    if (!failure.isUndefined() && !failure.isNull()) {
        *error = (failure.isObject() ? failure.toObject().value("message").toString() : failure.toString()).left(kMaxErrorChars);
        return {};
    }
    if (config.kind == LocalModelConfig::Kind::Ollama) {
        if (object.value("response").isString()) {
            return object.value("response").toString();
        }
    } else if (const QJsonValue text = object.value("choices").toArray().first().toObject().value("text"); text.isString()) {
        return text.toString();
    }
    *error = QStringLiteral("The local model server sent an unexpected answer.");
    return {};
}

}  // namespace je
