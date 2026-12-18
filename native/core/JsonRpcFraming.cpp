#include "core/JsonRpcFraming.h"

#include <QJsonDocument>
#include <QList>

namespace je {

namespace {

constexpr QByteArrayView kHeaderEnd = "\r\n\r\n";
constexpr QByteArrayView kContentLength = "content-length";
// 標頭只有幾行；超過這個大小仍找不到結尾就是垃圾輸出。
// A header is a few lines; this much data without its terminator is garbage output.
constexpr qsizetype kMaxHeaderSize = 64 * 1024;

// 標頭裡的 Content-Length，沒有或不合法時回傳 -1
// The Content-Length in a header block, or -1 when it is missing or invalid.
qsizetype contentLength(QByteArrayView header) {
    const QList<QByteArray> lines = header.toByteArray().split('\n');
    for (const QByteArray& rawLine : lines) {
        const qsizetype colon = rawLine.indexOf(':');
        if (colon < 0) {
            continue;
        }
        if (rawLine.left(colon).trimmed().toLower() != kContentLength) {
            continue;
        }
        bool ok = false;
        const qlonglong value = rawLine.mid(colon + 1).trimmed().toLongLong(&ok);
        if (!ok || value < 0 || value > MessageFramer::kMaxMessageSize) {
            return -1;
        }
        return static_cast<qsizetype>(value);
    }
    return -1;
}

}  // namespace

void MessageFramer::append(const QByteArray& chunk) {
    buffer_.append(chunk);
}

std::optional<QByteArray> MessageFramer::next() {
    while (true) {
        const qsizetype headerEnd = buffer_.indexOf(kHeaderEnd);
        if (headerEnd < 0) {
            // 伺服器在 stdout 印出沒有空行的雜訊時，緩衝區不可無限成長；保留可能是結尾前半的最後幾個位元組。
            // Noise on stdout without a blank line must not grow the buffer forever. Keep the last bytes in case
            // they begin a terminator.
            if (buffer_.size() > kMaxHeaderSize) {
                ++malformed_;
                buffer_.remove(0, buffer_.size() - (kHeaderEnd.size() - 1));
            }
            return std::nullopt;
        }
        const qsizetype length = contentLength(QByteArrayView(buffer_).first(headerEnd));
        const qsizetype bodyStart = headerEnd + kHeaderEnd.size();
        if (length < 0) {
            // 標頭損壞：丟掉它，繼續找下一個
            // A broken header: drop it and look for the next one.
            ++malformed_;
            buffer_.remove(0, bodyStart);
            continue;
        }
        if (buffer_.size() - bodyStart < length) {
            return std::nullopt;
        }
        QByteArray body = buffer_.mid(bodyStart, length);
        buffer_.remove(0, bodyStart + length);
        return body;
    }
}

std::optional<MessageFramer::Message> MessageFramer::nextMessage() {
    const auto body = next();
    if (!body) {
        return std::nullopt;
    }
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(*body, &error);
    if (error.error != QJsonParseError::NoError) {
        return Message{{}, error.errorString()};
    }
    if (!document.isObject()) {
        return Message{{}, QStringLiteral("expected a JSON object")};
    }
    return Message{document.object(), {}};
}

QByteArray MessageFramer::encode(const QJsonObject& message) {
    const QByteArray body = QJsonDocument(message).toJson(QJsonDocument::Compact);
    QByteArray framed = "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n";
    framed.append(body);
    return framed;
}

}  // namespace je
