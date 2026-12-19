#pragma once

#include <QByteArray>

#include <optional>

namespace je {

/// AES-256-GCM（Windows 用 CNG，其他平台用 OpenSSL）。nonce 12 位元組；密文後接 16 位元組驗證標籤。驗證失敗時回傳空值。
/// AES-256-GCM through Windows CNG, or OpenSSL elsewhere. The nonce is 12 bytes; the ciphertext is followed by a 16-byte tag.
/// Returns nothing when authentication fails.
std::optional<QByteArray> sealAesGcm(const QByteArray& key, const QByteArray& nonce, const QByteArray& plaintext);
std::optional<QByteArray> openAesGcm(const QByteArray& key, const QByteArray& nonce, const QByteArray& sealed);

/// 共同編輯的連線加密：每條連線用雙方的隨機鹽由工作階段密鑰導出自己的金鑰，兩個方向各有計數器作 nonce。
/// Encryption for a shared-editing connection. Each connection derives its own key from the session secret
/// and both sides' random salts, and each direction counts its own nonces.
class SecureChannel {
public:
    static constexpr qsizetype kSaltBytes = 16;
    static constexpr qsizetype kMaxFrame = 4 * 1024 * 1024;

    SecureChannel(const QByteArray& secret, const QByteArray& guestSalt, const QByteArray& hostSalt, bool host);

    /// 加上 4 位元組長度的加密訊框 / An encrypted frame with a 4-byte length prefix.
    std::optional<QByteArray> seal(const QByteArray& plaintext);
    /// 從緩衝區取出一個完整訊框並解密；資料不足時 ready 為假；驗證失敗或過大時 failed 為真。
    /// Take one complete frame from the buffer and decrypt it. ready is false when more data is needed;
    /// failed is true on an authentication failure or an oversized frame.
    struct Opened {
        bool ready = false;
        bool failed = false;
        QByteArray plaintext;
    };
    Opened open(QByteArray& buffer);

private:
    QByteArray nonce(quint32 direction, quint64 counter) const;

    QByteArray key_;
    quint32 sendDirection_;
    quint32 receiveDirection_;
    quint64 sent_ = 0;
    quint64 received_ = 0;
};

/// 不加密的開場訊框：魔術字串加上隨機鹽 / The unencrypted opening frame: a magic string plus a random salt.
QByteArray secureHello(const QByteArray& salt);
/// 緩衝區夠長時取出對方的鹽 / Take the peer's salt once the buffer is long enough.
std::optional<QByteArray> takeSecureHello(QByteArray& buffer, bool* invalid);

}  // namespace je
