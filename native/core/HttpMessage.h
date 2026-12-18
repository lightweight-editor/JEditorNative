#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>

#include <utility>

namespace je {

inline constexpr qsizetype kMaxHttpHeader = 16 * 1024;
inline constexpr qsizetype kMaxHttpBody = 1024 * 1024;

/// 本機服務用的最小 HTTP/1.1 請求：只接受 Content-Length，不接受分段傳輸。標頭名稱轉成小寫。
/// The minimal HTTP/1.1 request a local service needs: Content-Length only, no chunked transfer.
/// Header names are lower-cased.
struct HttpRequest {
    QByteArray method;
    QByteArray path;
    QHash<QByteArray, QByteArray> headers;
    QByteArray body;
};

struct HttpParse {
    enum class State { Incomplete, Complete, Invalid, TooLarge };
    State state = State::Incomplete;
    HttpRequest request;
};

HttpParse parseHttpRequest(const QByteArray& buffer);
QByteArray httpResponse(int status, const QByteArray& reason, const QByteArray& contentType, const QByteArray& body,
                        const QList<std::pair<QByteArray, QByteArray>>& headers = {});

}  // namespace je
