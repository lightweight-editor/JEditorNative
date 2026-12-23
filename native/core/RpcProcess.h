#pragma once

#include <QJsonObject>
#include <QObject>
#include <QProcessEnvironment>
#include <QStringList>

#include <memory>

namespace je {

class DapInbox;

/// 每次啟動都使用新的通道，舊的強制結束期限不會影響下一個程序。
/// One channel per launch keeps a previous process's shutdown deadline local to that process.
class RpcProcess final : public QObject {
    Q_OBJECT

public:
    enum class Peer { LanguageServer, DebugAdapter };

    struct Launch {
        Peer peer;
        QStringList command;
        QString directory;
        QProcessEnvironment environment{QProcessEnvironment::InheritFromParent};
        /// 第一則訊息之前先寫進 stdin 的內容 / Written to stdin before the first message.
        QByteArray input{};
    };

    explicit RpcProcess(Launch launch, QObject* parent);
    ~RpcProcess() override;
    bool isRunning() const { return running_; }

signals:
    // 送到背景執行緒的命令，依啟動、寫入、關閉的順序處理。
    // Commands for the I/O thread, delivered in launch, write, shutdown order.
    void write(const QJsonObject& message);
    void killAfter(int timeoutMs);

    // 回到用戶端所屬的執行緒 / Back on the client's thread.
    void message(const QJsonObject& message);
    void logMessage(const QString& text);
    void exited(int exitCode, bool crashed, const QString& errorOutput);

private:
    Q_SIGNAL void released();
    void drainAdapter();
    void finish(int exitCode, bool crashed, const QString& errors);
    std::shared_ptr<DapInbox> inbox_;
    bool running_ = true;
};

}  // namespace je
