#include "core/SecureChannel.h"

#include <QCryptographicHash>
#include <QMessageAuthenticationCode>
#include <QtEndian>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <bcrypt.h>
#elif __has_include(<openssl/evp.h>)
// 其他平台用 OpenSSL 的 libcrypto（同樣的 AES-256-GCM，與 Windows 端互通）
// Elsewhere OpenSSL's libcrypto provides the same AES-256-GCM, interoperable with the Windows side.
#include <openssl/evp.h>
#define JE_SECURE_CHANNEL_OPENSSL 1
#endif

#include <array>
#include <memory>

namespace je {

namespace {

constexpr qsizetype kKeyBytes = 32;
constexpr qsizetype kNonceBytes = 12;
constexpr qsizetype kTagBytes = 16;
constexpr qsizetype kLengthBytes = 4;
constexpr char kMagic[] = "JESHARE1";
constexpr qsizetype kMagicBytes = 8;
constexpr quint32 kHostToGuest = 1;
constexpr quint32 kGuestToHost = 2;

#ifdef Q_OS_WIN
// 一次加解密：失敗時回傳空值，包含驗證標籤不符 / One encryption or decryption; nothing on failure, including a tag mismatch.
std::optional<QByteArray> aesGcm(bool encrypt, const QByteArray& key, const QByteArray& nonce, const QByteArray& input,
                                 QByteArray tag) {
    if (key.size() != kKeyBytes || nonce.size() != kNonceBytes || tag.size() != kTagBytes) {
        return {};
    }
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_KEY_HANDLE handle = nullptr;
    QByteArray output(input.size(), Qt::Uninitialized);
    bool ok = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_AES_ALGORITHM, nullptr, 0))
              && BCRYPT_SUCCESS(BCryptSetProperty(algorithm, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                                                  sizeof(BCRYPT_CHAIN_MODE_GCM), 0))
              && BCRYPT_SUCCESS(BCryptGenerateSymmetricKey(algorithm, &handle, nullptr, 0,
                                                           reinterpret_cast<PUCHAR>(const_cast<char*>(key.constData())),
                                                           static_cast<ULONG>(key.size()), 0));
    if (ok) {
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = reinterpret_cast<PUCHAR>(const_cast<char*>(nonce.constData()));
        info.cbNonce = static_cast<ULONG>(nonce.size());
        info.pbTag = reinterpret_cast<PUCHAR>(tag.data());
        info.cbTag = static_cast<ULONG>(tag.size());
        ULONG written = 0;
        auto* in = reinterpret_cast<PUCHAR>(const_cast<char*>(input.constData()));
        auto* out = reinterpret_cast<PUCHAR>(output.data());
        const auto size = static_cast<ULONG>(input.size());
        ok = BCRYPT_SUCCESS(encrypt ? BCryptEncrypt(handle, in, size, &info, nullptr, 0, out, size, &written, 0)
                                    : BCryptDecrypt(handle, in, size, &info, nullptr, 0, out, size, &written, 0));
        if (ok && encrypt) {
            output += tag;
        }
    }
    if (handle) {
        BCryptDestroyKey(handle);
    }
    if (algorithm) {
        BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    return ok ? std::optional<QByteArray>(output) : std::nullopt;
}
#elif defined(JE_SECURE_CHANNEL_OPENSSL)
// 一次加解密：失敗時回傳空值，包含驗證標籤不符 / One encryption or decryption; nothing on failure, including a tag mismatch.
std::optional<QByteArray> aesGcm(bool encrypt, const QByteArray& key, const QByteArray& nonce, const QByteArray& input,
                                 QByteArray tag) {
    if (key.size() != kKeyBytes || nonce.size() != kNonceBytes || tag.size() != kTagBytes) {
        return {};
    }
    const std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> context(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    if (!context) {
        return {};
    }
    auto* cipher = context.get();
    const auto* keyBytes = reinterpret_cast<const unsigned char*>(key.constData());
    const auto* nonceBytes = reinterpret_cast<const unsigned char*>(nonce.constData());
    const auto* in = reinterpret_cast<const unsigned char*>(input.constData());
    QByteArray output(input.size(), Qt::Uninitialized);
    auto* out = reinterpret_cast<unsigned char*>(output.data());
    const int size = static_cast<int>(input.size());
    const int mode = encrypt ? 1 : 0;
    int written = 0;
    int finished = 0;
    // 空的輸入不呼叫 Update：輸出指標為空時 OpenSSL 會把它當成附加資料
    // Empty input skips Update: with a null output pointer OpenSSL would treat it as additional data.
    bool ok = EVP_CipherInit_ex(cipher, EVP_aes_256_gcm(), nullptr, nullptr, nullptr, mode) == 1
              && EVP_CIPHER_CTX_ctrl(cipher, EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(kNonceBytes), nullptr) == 1
              && EVP_CipherInit_ex(cipher, nullptr, nullptr, keyBytes, nonceBytes, mode) == 1
              && (size == 0 || EVP_CipherUpdate(cipher, out, &written, in, size) == 1);
    if (ok && !encrypt) {
        ok = EVP_CIPHER_CTX_ctrl(cipher, EVP_CTRL_GCM_SET_TAG, static_cast<int>(kTagBytes), tag.data()) == 1;
    }
    ok = ok && EVP_CipherFinal_ex(cipher, out + written, &finished) == 1;
    if (ok && encrypt) {
        ok = EVP_CIPHER_CTX_ctrl(cipher, EVP_CTRL_GCM_GET_TAG, static_cast<int>(kTagBytes), tag.data()) == 1;
        output += tag;
    }
    return ok ? std::optional<QByteArray>(output) : std::nullopt;
}
#endif

}  // namespace

std::optional<QByteArray> sealAesGcm(const QByteArray& key, const QByteArray& nonce, const QByteArray& plaintext) {
#if defined(Q_OS_WIN) || defined(JE_SECURE_CHANNEL_OPENSSL)
    return aesGcm(true, key, nonce, plaintext, QByteArray(kTagBytes, '\0'));
#else
    Q_UNUSED(key) Q_UNUSED(nonce) Q_UNUSED(plaintext)
    return {};
#endif
}

std::optional<QByteArray> openAesGcm(const QByteArray& key, const QByteArray& nonce, const QByteArray& sealed) {
#if defined(Q_OS_WIN) || defined(JE_SECURE_CHANNEL_OPENSSL)
    if (sealed.size() < kTagBytes) {
        return {};
    }
    return aesGcm(false, key, nonce, sealed.chopped(kTagBytes), sealed.right(kTagBytes));
#else
    Q_UNUSED(key) Q_UNUSED(nonce) Q_UNUSED(sealed)
    return {};
#endif
}

SecureChannel::SecureChannel(const QByteArray& secret, const QByteArray& guestSalt, const QByteArray& hostSalt, bool host)
    : key_(QMessageAuthenticationCode::hash(QByteArrayLiteral("jeditor-share-v1") + guestSalt + hostSalt, secret,
                                            QCryptographicHash::Sha256)),
      sendDirection_(host ? kHostToGuest : kGuestToHost), receiveDirection_(host ? kGuestToHost : kHostToGuest) {}

QByteArray SecureChannel::nonce(quint32 direction, quint64 counter) const {
    QByteArray bytes(kNonceBytes, Qt::Uninitialized);
    qToBigEndian(direction, bytes.data());
    qToBigEndian(counter, bytes.data() + sizeof(quint32));
    return bytes;
}

std::optional<QByteArray> SecureChannel::seal(const QByteArray& plaintext) {
    const auto sealed = sealAesGcm(key_, nonce(sendDirection_, sent_++), plaintext);
    if (!sealed || sealed->size() > kMaxFrame) {
        return {};
    }
    QByteArray frame(kLengthBytes, Qt::Uninitialized);
    qToBigEndian(static_cast<quint32>(sealed->size()), frame.data());
    return frame + *sealed;
}

SecureChannel::Opened SecureChannel::open(QByteArray& buffer) {
    if (buffer.size() < kLengthBytes) {
        return {};
    }
    const auto length = static_cast<qsizetype>(qFromBigEndian<quint32>(buffer.constData()));
    if (length > kMaxFrame || length < kTagBytes) {
        return {false, true, {}};
    }
    if (buffer.size() < kLengthBytes + length) {
        return {};
    }
    const QByteArray sealed = buffer.mid(kLengthBytes, length);
    buffer.remove(0, kLengthBytes + length);
    const auto plaintext = openAesGcm(key_, nonce(receiveDirection_, received_++), sealed);
    return plaintext ? Opened{true, false, *plaintext} : Opened{false, true, {}};
}

QByteArray secureHello(const QByteArray& salt) {
    return QByteArray(kMagic, kMagicBytes) + salt;
}

std::optional<QByteArray> takeSecureHello(QByteArray& buffer, bool* invalid) {
    const qsizetype size = kMagicBytes + SecureChannel::kSaltBytes;
    *invalid = false;
    if (buffer.size() < size) {
        *invalid = !QByteArray(kMagic, kMagicBytes).startsWith(buffer.left(kMagicBytes));
        return {};
    }
    if (!buffer.startsWith(QByteArray(kMagic, kMagicBytes))) {
        *invalid = true;
        return {};
    }
    const QByteArray salt = buffer.mid(kMagicBytes, SecureChannel::kSaltBytes);
    buffer.remove(0, size);
    return salt;
}

}  // namespace je
