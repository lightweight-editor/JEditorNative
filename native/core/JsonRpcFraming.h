#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>

#include <optional>

namespace je {

/// 把語言伺服器的位元組流切成一則則 JSON-RPC 訊息（Content-Length 標頭）。
/// Splits a language server's byte stream into JSON-RPC messages framed by Content-Length headers.
class MessageFramer {
public:
    /// 單則訊息的上限，超過視為串流損壞 / Largest accepted message; anything bigger means a corrupt stream.
    static constexpr qsizetype kMaxMessageSize = 256 * 1024 * 1024;

    /// 加入收到的位元組 / Append received bytes.
    void append(const QByteArray& chunk);

    /// 取出下一則完整訊息的內容，還不完整時回傳空值。
    /// The body of the next complete message, or nothing while it is still incomplete.
    /// A header without a valid Content-Length is dropped and counted in malformedCount().
    std::optional<QByteArray> next();

    struct Message {
        QJsonObject object;
        QString error;
    };

    /// 無完整訊息時回傳空值。壞掉的 JSON 會帶著錯誤回傳，讓下一則仍能讀取。
    /// An incomplete frame returns nothing. Invalid JSON returns an error so the next frame is still read.
    std::optional<Message> nextMessage();

    /// 被丟棄的損壞標頭數 / How many malformed headers were dropped.
    int malformedCount() const { return malformed_; }

    /// 緩衝區裡還沒處理的位元組數 / Bytes still buffered.
    qsizetype pendingBytes() const { return buffer_.size(); }

    /// 把訊息編碼成帶標頭的位元組 / Encode a message with its header.
    static QByteArray encode(const QJsonObject& message);

private:
    QByteArray buffer_;
    int malformed_ = 0;
};

}  // namespace je
