#include "core/DapClient.h"

#include <QJsonDocument>
#include <QPointer>

#include <utility>

namespace je {

namespace {

constexpr int kKillWaitMs = 1000;
// 錯誤輸出只留最後這麼多字元，夠判斷原因又不會無限長大
// Only this much of the error output is kept: enough to tell the cause, never growing without bound.
constexpr qsizetype kErrorOutputLimit = 16 * 1024;

}  // namespace

DapClient::DapClient(QObject* parent) : QObject(parent) {}

DapClient::~DapClient() {
    if (process_ != nullptr) {
        process_->disconnect(this);
        kill();
    }
}

bool DapClient::start(const QStringList& command, const QString& workingDirectory,
                      const QProcessEnvironment& environment) {
    if (command.isEmpty() || isRunning()) {
        return false;
    }
    if (process_ != nullptr) {
        process_->deleteLater();
    }
    framer_ = MessageFramer();
    errorOutput_.clear();
    process_ = new QProcess(this);
    process_->setProgram(command.first());
    process_->setArguments(command.mid(1));
    process_->setWorkingDirectory(workingDirectory);
    process_->setProcessEnvironment(environment);
    connect(process_, &QProcess::readyReadStandardOutput, this, [this] { receive(process_->readAllStandardOutput()); });
    connect(process_, &QProcess::readyReadStandardError, this, [this] {
        errorOutput_.append(QString::fromUtf8(process_->readAllStandardError()));
        if (errorOutput_.size() > kErrorOutputLimit) {
            errorOutput_ = errorOutput_.right(kErrorOutputLimit);
        }
    });
    connect(process_, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus) {
        // 結束時管道裡可能還有最後幾則訊息（例如程式最後的輸出），先讀完再宣告結束
        // The pipe can still hold the last messages (the program's final output, say) when the
        // adapter exits: read them before announcing the exit.
        receive(process_->readAllStandardOutput());
        failPending(QStringLiteral("debug adapter exited"));
        emit exited(exitCode);
    });
    process_->start();
    if (!process_->waitForStarted()) {
        emit logMessage(QStringLiteral("Could not start %1: %2").arg(command.first(), process_->errorString()));
        process_->deleteLater();
        process_ = nullptr;
        return false;
    }
    return true;
}

void DapClient::kill() {
    if (isRunning()) {
        process_->kill();
        process_->waitForFinished(kKillWaitMs);
    }
}

bool DapClient::isRunning() const {
    return process_ != nullptr && process_->state() != QProcess::NotRunning;
}

int DapClient::request(const QString& command, const QJsonObject& arguments, QObject* context, ResponseHandler handler) {
    const int seq = nextSeq_;
    // 回應到達時 context 已經不在（例如面板關了），就不呼叫處理函式
    // When the context is gone by the time the answer arrives, the handler is not called.
    const QPointer<QObject> guard(context);
    pending_.insert(seq, [guard, handler = std::move(handler)](bool success, const QJsonObject& body, const QString& message) {
        if (guard != nullptr && handler) {
            handler(success, body, message);
        }
    });
    QJsonObject message{{"type", "request"}, {"command", command}};
    if (!arguments.isEmpty()) {
        message.insert("arguments", arguments);
    }
    send(message);
    return seq;
}

void DapClient::send(QJsonObject message) {
    message.insert("seq", nextSeq_++);
    emit messageSent(message);
    if (process_ != nullptr && process_->state() == QProcess::Running) {
        process_->write(MessageFramer::encode(message));
    }
}

void DapClient::receive(const QByteArray& bytes) {
    framer_.append(bytes);
    while (const std::optional<QByteArray> body = framer_.next()) {
        QJsonParseError parseError{};
        const QJsonDocument document = QJsonDocument::fromJson(*body, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            emit logMessage(QStringLiteral("Unreadable message from the debug adapter: %1").arg(parseError.errorString()));
            continue;
        }
        handleMessage(document.object());
    }
}

void DapClient::handleMessage(const QJsonObject& message) {
    const QString type = message.value("type").toString();
    if (type == "response") {
        handleResponse(message);
    } else if (type == "event") {
        emit event(message.value("event").toString(), message.value("body").toObject());
    } else if (type == "request") {
        handleReverseRequest(message);
    }
}

void DapClient::handleResponse(const QJsonObject& message) {
    const ResponseHandler handler = pending_.take(message.value("request_seq").toInt());
    if (handler) {
        handler(message.value("success").toBool(), message.value("body").toObject(), message.value("message").toString());
    }
}

void DapClient::handleReverseRequest(const QJsonObject& message) {
    // 我們以 internalConsole 啟動，不提供 runInTerminal 等反向請求：一律回覆不支援，
    // 轉接器才不會一直等下去。
    // We launch with internalConsole and offer no reverse requests such as runInTerminal: each gets
    // an unsupported reply so the adapter never waits for one.
    const QString command = message.value("command").toString();
    send({{"type", "response"},
          {"request_seq", message.value("seq")},
          {"command", command},
          {"success", false},
          {"message", QStringLiteral("%1 is not supported").arg(command)}});
}

void DapClient::failPending(const QString& reason) {
    const auto handlers = std::exchange(pending_, {});
    for (const ResponseHandler& handler : handlers) {
        handler(false, {}, reason);
    }
}

}  // namespace je
