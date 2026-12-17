#pragma once

#include "core/JsonRpcFraming.h"

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <functional>

namespace je {

/// 透過標準輸入輸出與一個除錯轉接器（Debug Adapter Protocol）對話的用戶端。
/// A client talking to one debug adapter (Debug Adapter Protocol) over standard input and output.
///
/// DAP frames messages like LSP (Content-Length) but numbers them with `seq` and answers with
/// `request_seq`. Every callback runs on the thread that owns this object.
class DapClient : public QObject {
    Q_OBJECT

public:
    /// 回應的處理函式；success 為假時 message 是轉接器給的原因。
    /// A response handler; when success is false, message is the adapter's reason.
    using ResponseHandler = std::function<void(bool success, const QJsonObject& body, const QString& message)>;

    explicit DapClient(QObject* parent = nullptr);
    ~DapClient() override;

    /// 啟動轉接器程式；無法啟動時回傳 false / Start the adapter program; false when it cannot start.
    bool start(const QStringList& command, const QString& workingDirectory, const QProcessEnvironment& environment);
    /// 立即結束轉接器（先送 disconnect 由呼叫端負責）/ End the adapter now (sending disconnect is the caller's job).
    void kill();
    bool isRunning() const;

    /// 送出請求並回傳它的 seq；context 消失後不再呼叫 handler。
    /// Send a request and return its seq; handler is not called once context has been destroyed.
    int request(const QString& command, const QJsonObject& arguments, QObject* context, ResponseHandler handler);

    /// 處理收到的位元組；測試時可以直接餵入錄好的訊息。
    /// Handle received bytes; tests feed recorded messages through it directly.
    void receive(const QByteArray& bytes);

    /// 轉接器 stderr 的內容（啟動失敗時用來判斷原因）/ What the adapter wrote to stderr, to tell why a start failed.
    QString errorOutput() const { return errorOutput_; }

signals:
    void event(const QString& name, const QJsonObject& body);
    /// 每一則送出的訊息（測試與記錄用）/ Every message sent, for tests and logging.
    void messageSent(const QJsonObject& message);
    void logMessage(const QString& text);
    /// 轉接器程序結束了 / The adapter process ended.
    void exited(int exitCode);

private:
    void send(QJsonObject message);
    void handleMessage(const QJsonObject& message);
    void handleResponse(const QJsonObject& message);
    void handleReverseRequest(const QJsonObject& message);
    void failPending(const QString& reason);

    QProcess* process_ = nullptr;
    MessageFramer framer_;
    QHash<int, ResponseHandler> pending_;
    QString errorOutput_;
    int nextSeq_ = 1;
};

}  // namespace je
