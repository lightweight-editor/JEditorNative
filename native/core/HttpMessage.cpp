#include "core/HttpMessage.h"

namespace je {

namespace {

constexpr char kHeaderEnd[] = "\r\n\r\n";
constexpr qsizetype kHeaderEndLength = 4;
constexpr int kRequestLineParts = 3;

bool parseHeaders(const QList<QByteArray>& lines, HttpRequest& request) {
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const qsizetype colon = lines[i].indexOf(':');
        if (colon <= 0) {
            return false;
        }
        const QByteArray name = lines[i].left(colon).trimmed().toLower();
        if (name.isEmpty() || name.contains(' ') || request.headers.contains(name)) {
            return false;
        }
        request.headers.insert(name, lines[i].mid(colon + 1).trimmed());
    }
    return true;
}

}  // namespace

HttpParse parseHttpRequest(const QByteArray& buffer) {
    const qsizetype end = buffer.indexOf(kHeaderEnd);
    if (end < 0) {
        return {buffer.size() > kMaxHttpHeader ? HttpParse::State::TooLarge : HttpParse::State::Incomplete, {}};
    }
    if (end > kMaxHttpHeader) {
        return {HttpParse::State::TooLarge, {}};
    }
    const QList<QByteArray> lines = buffer.left(end).split('\n');
    QList<QByteArray> cleaned;
    for (const QByteArray& line : lines) {
        cleaned.append(line.endsWith('\r') ? line.chopped(1) : line);
    }
    const QList<QByteArray> start = cleaned.value(0).split(' ');
    HttpRequest request;
    if (start.size() != kRequestLineParts || !start[2].startsWith("HTTP/1.") || !parseHeaders(cleaned, request)) {
        return {HttpParse::State::Invalid, {}};
    }
    request.method = start[0];
    request.path = start[1];
    if (request.headers.contains("transfer-encoding")) {
        return {HttpParse::State::Invalid, {}};
    }
    bool ok = true;
    const QByteArray lengthText = request.headers.value("content-length", "0");
    const qsizetype length = lengthText.toLongLong(&ok);
    if (!ok || length < 0) {
        return {HttpParse::State::Invalid, {}};
    }
    if (length > kMaxHttpBody) {
        return {HttpParse::State::TooLarge, {}};
    }
    const qsizetype bodyStart = end + kHeaderEndLength;
    if (buffer.size() - bodyStart < length) {
        return {HttpParse::State::Incomplete, {}};
    }
    request.body = buffer.mid(bodyStart, length);
    return {HttpParse::State::Complete, std::move(request)};
}

QByteArray httpResponse(int status, const QByteArray& reason, const QByteArray& contentType, const QByteArray& body,
                        const QList<std::pair<QByteArray, QByteArray>>& headers) {
    QByteArray response = "HTTP/1.1 " + QByteArray::number(status) + ' ' + reason + "\r\n";
    if (!contentType.isEmpty()) {
        response += "Content-Type: " + contentType + "\r\n";
    }
    for (const auto& [name, value] : headers) {
        response += name + ": " + value + "\r\n";
    }
    response += "Content-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    return response;
}

}  // namespace je
