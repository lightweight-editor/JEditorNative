#include "core/WorkspaceDiagnostics.h"

#include "core/LspClient.h"

#include <QTimer>
#include <QUuid>

namespace je {

namespace {

// 打字時伺服器會連續回答，隔一下再問 / The server answers again and again while typing, so leave a pause.
constexpr int kPauseMs = 1000;
// 伺服器取消請求很正常（內容改了），一直失敗就不再問 / A cancelled request is normal (the content changed); give up when it keeps failing.
constexpr int kMaxFailures = 5;

QJsonObject provider(const LspClient& client) {
    return client.capabilities().value("diagnosticProvider").toObject();
}

}  // namespace

WorkspaceDiagnostics::WorkspaceDiagnostics(LspClient* client, QObject* parent)
    : QObject(parent), client_(client), token_(QUuid::createUuid().toString(QUuid::WithoutBraces)), pauseMs_(kPauseMs) {
    connect(client, &LspClient::partialResult, this, [this](const QJsonValue& token, const QJsonValue& value) {
        if (token.toString() == token_) {
            take(value);
        }
    });
}

bool WorkspaceDiagnostics::supportedBy(const LspClient& client) {
    return provider(client).value("workspaceDiagnostics").toBool();
}

void WorkspaceDiagnostics::start() {
    pull();
}

void WorkspaceDiagnostics::pull() {
    if (!client_ || !client_->isRunning()) {
        return;
    }
    QJsonArray previous;
    for (auto it = results_.cbegin(); it != results_.cend(); ++it) {
        previous.append(QJsonObject{{"uri", it.key()}, {"value", it.value()}});
    }
    QJsonObject params{{"previousResultIds", previous}, {"partialResultToken", token_}};
    if (const QJsonValue identifier = provider(*client_).value("identifier"); identifier.isString()) {
        params.insert("identifier", identifier);
    }
    client_->request("workspace/diagnostic", params, this, [this](const QJsonValue& result, const QJsonObject& error) {
        failures_ = error.isEmpty() ? 0 : failures_ + 1;
        if (error.isEmpty()) {
            take(result);
        }
        if (failures_ < kMaxFailures) {
            QTimer::singleShot(pauseMs_ * (failures_ + 1), this, &WorkspaceDiagnostics::pull);
        }
    });
}

void WorkspaceDiagnostics::take(const QJsonValue& report) {
    for (const QJsonValue& value : report.toObject().value("items").toArray()) {
        const QJsonObject item = value.toObject();
        const QString uri = item.value("uri").toString();
        const QString path = uriToPath(uri);
        if (path.isEmpty()) {
            continue;
        }
        if (const QString id = item.value("resultId").toString(); !id.isEmpty()) {
            results_.insert(uri, id);
        } else {
            results_.remove(uri);
        }
        if (item.value("kind").toString() == QStringLiteral("full")) {
            emit reported(path, item.value("items").toArray());
        }
    }
}

}  // namespace je
