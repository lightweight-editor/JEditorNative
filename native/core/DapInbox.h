#pragma once

#include <QJsonObject>
#include <QList>
#include <QMutex>

#include <list>
#include <optional>
#include <queue>

namespace je {

/// 回應、事件與結束通知維持原順序，顯示落後時只能淘汰輸出文字。
/// Preserve replies, events and exit order. Only output text can be evicted when rendering lags.
class DapInbox final {
public:
    struct Exit {
        int code;
        bool crashed;
        QString errors;
    };
    struct Batch {
        QList<QJsonObject> messages;
        std::optional<Exit> exit;
        bool omitted = false;
        bool more = false;
    };

    // 只有第一則待處理的訊息要喚醒用戶端 / Only the first pending message needs to wake the client.
    bool append(const QJsonObject& message);
    bool finish(Exit exit);
    Batch take();

private:
    struct Packet {
        QJsonObject message;
        qsizetype characters = 0;
        qsizetype lines = 0;
    };
    bool push(Packet packet, bool omitted = false);

    QMutex lock_;
    std::list<Packet> pending_;
    std::queue<std::list<Packet>::iterator> output_;
    std::optional<Exit> exit_;
    qsizetype characters_ = 0;
    qsizetype lines_ = 0;
    bool omitted_ = false;
    bool scheduled_ = false;
};

}  // namespace je
