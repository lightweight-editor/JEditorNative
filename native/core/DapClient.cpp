#include "core/DapClient.h"

#include "core/RpcProcess.h"

#include <QFileInfo>
#include <QPointer>

#include <utility>

namespace je {

DapClient::DapClient(QObject* parent) : QObject(parent) {}

DapClient::~DapClient() = default;

bool DapClient::start(const QStringList& command, const QString& workingDirectory,
                      const QProcessEnvironment& environment, const QByteArray& input) {
    if (command.isEmpty() || command.first().trimmed().isEmpty() || process_ != nullptr) {
        return false;
    }
    errorOutput_.clear();
    // 保留使用者指定的直譯器不存在時的即時回饋。由系統查找的指令則交給背景程序。
    // Give immediate feedback for a missing explicit interpreter. Resolve PATH on the I/O thread.
    const QFileInfo program(command.first());
    if (program.isAbsolute() && !program.isFile()) {
        return false;
    }
    framer_ = MessageFramer();
    process_ = new RpcProcess({RpcProcess::Peer::DebugAdapter, command, workingDirectory, environment, input}, this);
    connect(process_, &RpcProcess::message, this, &DapClient::handleMessage);
    connect(process_, &RpcProcess::logMessage, this, &DapClient::logMessage);
    connect(process_, &RpcProcess::exited, this, [this](int exitCode, bool, const QString& errors) {
        errorOutput_ = errors;
        const QPointer<DapClient> guard(this);
        const auto handlers = std::exchange(pending_, {});
        for (const ResponseHandler& handler : handlers) {
            handler(false, {}, QStringLiteral("debug adapter exited"));
            if (!guard) {
                return;
            }
        }
        process_->deleteLater();
        process_ = nullptr;
        emit exited(exitCode);
    });
    return true;
}

void DapClient::kill(int timeoutMs) {
    if (process_ != nullptr) {
        process_->killAfter(timeoutMs);
    }
}

bool DapClient::isRunning() const {
    return process_ != nullptr && process_->isRunning();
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
    if (process_ != nullptr) {
        process_->write(message);
    }
    if (message.value("command") == "attach" && message.value("arguments").toObject().contains("endpoint")) {
        auto arguments = message.value("arguments").toObject();
        arguments.remove("endpoint");
        message.insert("arguments", arguments);
    }
    emit messageSent(message);
}

void DapClient::receive(const QByteArray& bytes) {
    framer_.append(bytes);
    while (const auto frame = framer_.nextMessage()) {
        if (frame->error.isEmpty()) {
            handleMessage(frame->object);
        } else {
            emit logMessage(QStringLiteral("Unreadable message from the debug adapter: %1").arg(frame->error));
        }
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

}  // namespace je
