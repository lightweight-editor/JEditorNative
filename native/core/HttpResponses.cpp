// HTTP Client 的另一半：curl 參數、遮住憑證、解析 curl 的輸出與回應紀錄。
// The other half of the HTTP Client: curl arguments, credential masking, parsing curl's output and the history.

#include "core/FileSave.h"
#include "core/HttpRequests.h"
#include "core/JsonFormat.h"
#include "core/Settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QRegularExpression>
#include <QStringDecoder>
#include <QUrl>
#include <QUrlQuery>

#include <utility>

namespace je {

namespace {

constexpr int kMaxRedirects = 10;
constexpr int kMaxHeaderBlocks = 32;
constexpr int kStatusClass = 100;
constexpr int kInformational = 1;
constexpr int kRedirection = 3;
constexpr qsizetype kSniffBytes = 8192;
constexpr qint64 kMaxIndexBytes = qint64{4} * 1024 * 1024;
constexpr int kJsonIndent = 2;
constexpr char kIndexFile[] = "http-requests-log.json";
constexpr char kMask[] = "****";

QString translate(const char* text) {
    return QCoreApplication::translate("HttpRequests", text);
}

bool isSensitiveName(const QString& name) {
    const QString lower = name.toLower();
    static const QStringList exact{QStringLiteral("authorization"), QStringLiteral("proxy-authorization"),
                                   QStringLiteral("cookie"), QStringLiteral("set-cookie")};
    static const QStringList parts{QStringLiteral("token"),  QStringLiteral("secret"), QStringLiteral("password"),
                                   QStringLiteral("apikey"), QStringLiteral("api-key"), QStringLiteral("api_key"),
                                   QStringLiteral("session"), QStringLiteral("auth")};
    if (exact.contains(lower)) {
        return true;
    }
    for (const QString& part : parts) {
        if (lower.contains(part)) {
            return true;
        }
    }
    return false;
}

QString quotedArgument(const QString& argument) {
    if (!argument.isEmpty() && !argument.contains(u' ') && !argument.contains(u'"')) {
        return argument;
    }
    return u'"' + QString(argument).replace(u'"', QStringLiteral("\\\"")) + u'"';
}

QString maskedHeaderArgument(const QString& argument) {
    static const QRegularExpression separators(QStringLiteral("[:;]"));
    const qsizetype separator = argument.indexOf(separators);
    if (separator <= 0 || !isSensitiveHttpHeader(argument.left(separator).trimmed())) {
        return argument;
    }
    return argument.left(separator).trimmed() + QStringLiteral(": ") + QLatin1String(kMask);
}

HttpResponseData parseHead(const QByteArray& head) {
    HttpResponseData data;
    const QList<QByteArray> lines = head.split('\n');
    const QString statusLine = QString::fromLatin1(lines.value(0)).trimmed();
    data.httpVersion = statusLine.section(u' ', 0, 0);
    data.status = statusLine.section(u' ', 1, 1).toInt();
    data.reason = statusLine.section(u' ', 2);
    for (qsizetype i = 1; i < lines.size(); ++i) {
        const QString line = QString::fromUtf8(lines.at(i)).trimmed();
        const qsizetype colon = line.indexOf(u':');
        if (colon > 0) {
            data.headers.append({line.left(colon).trimmed(), line.mid(colon + 1).trimmed()});
        }
    }
    return data;
}

// 之後還有一個回應的標頭塊：100 Continue、跟隨的轉址或代理伺服器的通道
// Another response's header block follows: 100 Continue, a followed redirect or a proxy tunnel.
bool isInterim(const HttpResponseData& data) {
    const int category = data.status / kStatusClass;
    return category == kInformational || (category == kRedirection && !httpHeaderValue(data.headers, QStringLiteral("Location")).isEmpty())
           || data.reason.contains(QLatin1String("Connection established"), Qt::CaseInsensitive);
}

bool isUtf8Text(const QByteArray& body) {
    const QByteArray sample = body.left(kSniffBytes);
    if (sample.contains('\0')) {
        return false;
    }
    // 有狀態的解碼器把切在多位元組字元中間的結尾留著，不算錯誤
    // A stateful decoder keeps a sequence cut at the sample's end pending instead of calling it an error.
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString text = decoder.decode(sample);
    return !decoder.hasError() && !text.contains(QChar::ReplacementCharacter);
}

HttpBodyKind sniffBody(const QByteArray& body) {
    const QByteArray start = body.left(kSniffBytes).trimmed();
    if (start.startsWith('{') || start.startsWith('[')) {
        return HttpBodyKind::Json;
    }
    if (start.startsWith('<')) {
        return start.toLower().contains("<html") ? HttpBodyKind::Html : HttpBodyKind::Xml;
    }
    return isUtf8Text(body) ? HttpBodyKind::Text : HttpBodyKind::Binary;
}

QJsonArray headersJson(const QList<HttpHeaderLine>& headers) {
    QJsonArray array;
    for (const HttpHeaderLine& header : headers) {
        array.append(QJsonArray{header.name, header.value});
    }
    return array;
}

QList<HttpHeaderLine> headersFromJson(const QJsonArray& array) {
    QList<HttpHeaderLine> headers;
    for (const QJsonValue& value : array) {
        const QJsonArray pair = value.toArray();
        headers.append({pair.at(0).toString(), pair.at(1).toString()});
    }
    return headers;
}

QJsonObject entryJson(const HttpHistoryEntry& entry) {
    return {{QStringLiteral("time"), entry.time.toUTC().toString(Qt::ISODateWithMs)},
            {QStringLiteral("title"), entry.title},
            {QStringLiteral("method"), entry.method},
            {QStringLiteral("url"), entry.url},
            {QStringLiteral("statusLine"), entry.statusLine},
            {QStringLiteral("status"), entry.status},
            {QStringLiteral("durationMs"), entry.durationMs},
            {QStringLiteral("size"), entry.size},
            {QStringLiteral("bodyFile"), entry.bodyFile},
            {QStringLiteral("error"), entry.error},
            {QStringLiteral("notes"), QJsonArray::fromStringList(entry.notes)},
            {QStringLiteral("requestHeaders"), headersJson(entry.requestHeaders)},
            {QStringLiteral("responseHeaders"), headersJson(entry.responseHeaders)}};
}

// 檔名只能是紀錄資料夾裡的單純檔名，壞掉的索引不能指到別處
// The body name must be a plain file inside the history folder; a damaged index cannot point elsewhere.
bool isPlainFileName(const QString& name) {
    return !name.isEmpty() && QFileInfo(name).fileName() == name && !name.startsWith(u'.') && !name.contains(u'\\')
           && !name.contains(u'/');
}

HttpHistoryEntry entryFromJson(const QJsonObject& object) {
    HttpHistoryEntry entry;
    entry.time = QDateTime::fromString(object.value(QStringLiteral("time")).toString(), Qt::ISODateWithMs);
    entry.title = object.value(QStringLiteral("title")).toString();
    entry.method = object.value(QStringLiteral("method")).toString();
    entry.url = object.value(QStringLiteral("url")).toString();
    entry.statusLine = object.value(QStringLiteral("statusLine")).toString();
    entry.status = object.value(QStringLiteral("status")).toInt();
    entry.durationMs = object.value(QStringLiteral("durationMs")).toInteger();
    entry.size = object.value(QStringLiteral("size")).toInteger();
    const QString body = object.value(QStringLiteral("bodyFile")).toString();
    entry.bodyFile = isPlainFileName(body) ? body : QString();
    entry.error = object.value(QStringLiteral("error")).toString();
    for (const QJsonValue& note : object.value(QStringLiteral("notes")).toArray()) {
        entry.notes.append(note.toString());
    }
    entry.requestHeaders = headersFromJson(object.value(QStringLiteral("requestHeaders")).toArray());
    entry.responseHeaders = headersFromJson(object.value(QStringLiteral("responseHeaders")).toArray());
    return entry;
}

QString uniqueBodyName(const QDir& dir, const HttpHistoryEntry& entry, const QString& extension) {
    // PyCharm 的命名：時間.狀態.副檔名 / PyCharm's naming: time.status.extension.
    const QString stem = entry.time.toString(QStringLiteral("yyyyMMdd'T'HHmmsszzz")) + u'.'
                         + (entry.status > 0 ? QString::number(entry.status) : QStringLiteral("error"));
    const QString suffix = extension.isEmpty() ? QStringLiteral("txt") : extension;
    QString name = stem + u'.' + suffix;
    for (int number = 1; QFileInfo::exists(dir.filePath(name)); ++number) {
        name = QStringLiteral("%1-%2.%3").arg(stem).arg(number).arg(suffix);
    }
    return name;
}

QString writeIndex(const QDir& dir, const QList<HttpHistoryEntry>& entries) {
    QJsonArray array;
    for (const HttpHistoryEntry& entry : entries) {
        array.append(entryJson(entry));
    }
    return writeFileReplacing(dir.filePath(QString::fromLatin1(kIndexFile)), QJsonDocument(array).toJson(QJsonDocument::Indented));
}

void appendHeaders(QStringList& lines, const QList<HttpHeaderLine>& headers) {
    for (const HttpHeaderLine& header : headers) {
        lines.append(header.name + QStringLiteral(": ") + header.value);
    }
}

}  // namespace

QStringList httpCurlArguments(const PreparedHttpRequest& request) {
    // --globoff：網址裡的 [] 與 {} 照字面送；--proto 只准 http／https，轉址也一樣
    // --globoff sends [] and {} in URLs literally; --proto allows only http and https, redirects included.
    QStringList arguments{QStringLiteral("--silent"),    QStringLiteral("--show-error"), QStringLiteral("--include"),
                          QStringLiteral("--globoff"),   QStringLiteral("--compressed"), QStringLiteral("--max-time"),
                          QString::number(kHttpMaxTimeSeconds), QStringLiteral("--max-filesize"),
                          QString::number(kHttpMaxBodyBytes), QStringLiteral("--proto"), QStringLiteral("=http,https")};
    if (request.followRedirects) {
        arguments << QStringLiteral("--location") << QStringLiteral("--proto-redir") << QStringLiteral("=http,https")
                  << QStringLiteral("--max-redirs") << QString::number(kMaxRedirects);
    }
    // HEAD 要用 --head，否則 curl 會一直等不會來的本文 / HEAD needs --head, or curl waits for a body that never comes.
    if (request.method == QLatin1String("HEAD")) {
        arguments << QStringLiteral("--head");
    } else {
        arguments << QStringLiteral("--request") << request.method;
    }
    // HTTP/2 不加 --http2：Windows 內建的 curl 沒有 HTTP/2，加了會直接失敗；支援的 curl 對 https 本來就會協商 h2
    // HTTP/2 adds no --http2: Windows' built-in curl lacks HTTP/2 and would refuse it, while a curl that has it
    // negotiates h2 for https anyway.
    const QString version = request.httpVersion.toUpper();
    if (version == QLatin1String("HTTP/1.1")) {
        arguments << QStringLiteral("--http1.1");
    } else if (version == QLatin1String("HTTP/1.0")) {
        arguments << QStringLiteral("--http1.0");
    }
    for (const HttpHeaderLine& header : request.headers) {
        // curl 用 "名稱;" 送出空值的標頭（"名稱:" 會刪掉它）/ curl sends an empty header as "Name;" ("Name:" removes it).
        arguments << QStringLiteral("--header")
                  << (header.value.isEmpty() ? header.name + u';' : header.name + QStringLiteral(": ") + header.value);
    }
    if (request.hasBody) {
        arguments << QStringLiteral("--data-binary") << QStringLiteral("@-");
    }
    arguments << QStringLiteral("--url") << request.url;
    return arguments;
}

bool isSensitiveHttpHeader(const QString& name) {
    return isSensitiveName(name);
}

QList<HttpHeaderLine> maskedHttpHeaders(const QList<HttpHeaderLine>& headers) {
    QList<HttpHeaderLine> masked = headers;
    for (HttpHeaderLine& header : masked) {
        if (isSensitiveHttpHeader(header.name) && !header.value.isEmpty()) {
            header.value = QString::fromLatin1(kMask);
        }
    }
    return masked;
}

QString maskedHttpUrl(const QString& url) {
    QUrl parsed(url);
    if (!parsed.isValid()) {
        return url;
    }
    bool changed = false;
    if (!parsed.password().isEmpty()) {
        parsed.setPassword(QString::fromLatin1(kMask));
        changed = true;
    }
    QUrlQuery query(parsed);
    QList<std::pair<QString, QString>> items = query.queryItems(QUrl::FullyEncoded);
    for (auto& item : items) {
        if (isSensitiveName(item.first) && !item.second.isEmpty()) {
            item.second = QString::fromLatin1(kMask);
            changed = true;
        }
    }
    if (!changed) {
        return url;
    }
    query.setQueryItems(items);
    parsed.setQuery(query);
    return parsed.toString(QUrl::FullyEncoded);
}

QString httpDisplayCommand(const QString& program, const QStringList& arguments) {
    QStringList shown{quotedArgument(program)};
    for (qsizetype i = 0; i < arguments.size(); ++i) {
        const QString previous = i > 0 ? arguments.at(i - 1) : QString();
        QString argument = arguments.at(i);
        if (previous == QLatin1String("--header")) {
            argument = maskedHeaderArgument(argument);
        } else if (previous == QLatin1String("--url")) {
            argument = maskedHttpUrl(argument);
        }
        shown.append(quotedArgument(argument));
    }
    return shown.join(u' ');
}

QString HttpResponseData::statusLine() const {
    QString line = httpVersion + u' ' + QString::number(status);
    if (!reason.isEmpty()) {
        line += u' ' + reason;
    }
    return line;
}

std::optional<HttpResponseData> parseCurlResponse(const QByteArray& output) {
    qsizetype position = 0;
    for (int block = 0; block < kMaxHeaderBlocks; ++block) {
        if (!QByteArrayView(output).mid(position).startsWith("HTTP/")) {
            return std::nullopt;
        }
        const qsizetype crlf = output.indexOf("\r\n\r\n", position);
        const qsizetype lf = output.indexOf("\n\n", position);
        qsizetype end = output.size();
        qsizetype separator = 0;
        if (crlf >= 0 && (lf < 0 || crlf < lf)) {
            end = crlf;
            separator = 4;
        } else if (lf >= 0) {
            end = lf;
            separator = 2;
        }
        HttpResponseData data = parseHead(output.mid(position, end - position));
        const qsizetype next = end + separator;
        if (isInterim(data) && QByteArrayView(output).mid(next).startsWith("HTTP/")) {
            position = next;
            continue;
        }
        data.body = output.mid(next);
        return data;
    }
    return std::nullopt;
}

QString httpHeaderValue(const QList<HttpHeaderLine>& headers, const QString& name) {
    for (const HttpHeaderLine& header : headers) {
        if (header.name.compare(name, Qt::CaseInsensitive) == 0) {
            return header.value;
        }
    }
    return {};
}

HttpBodyKind httpBodyKind(const QString& contentType, const QByteArray& body) {
    const QString type = contentType.section(u';', 0, 0).trimmed().toLower();
    if (type.isEmpty()) {
        return sniffBody(body);
    }
    if (type.endsWith(QLatin1String("/json")) || type.endsWith(QLatin1String("+json"))) {
        return HttpBodyKind::Json;
    }
    if (type.startsWith(QLatin1String("image/svg"))) {
        return HttpBodyKind::Xml;
    }
    if (type.startsWith(QLatin1String("image/"))) {
        return HttpBodyKind::Image;
    }
    if (type.contains(QLatin1String("html"))) {
        return HttpBodyKind::Html;
    }
    if (type.contains(QLatin1String("xml"))) {
        return HttpBodyKind::Xml;
    }
    return isUtf8Text(body) ? HttpBodyKind::Text : HttpBodyKind::Binary;
}

QString httpBodyExtension(HttpBodyKind kind, const QString& contentType) {
    const QString type = contentType.section(u';', 0, 0).trimmed().toLower();
    switch (kind) {
    case HttpBodyKind::Json: return QStringLiteral("json");
    case HttpBodyKind::Xml: return type.startsWith(QLatin1String("image/svg")) ? QStringLiteral("svg") : QStringLiteral("xml");
    case HttpBodyKind::Html: return QStringLiteral("html");
    case HttpBodyKind::Text: return QStringLiteral("txt");
    case HttpBodyKind::Binary: return QStringLiteral("bin");
    case HttpBodyKind::Image: break;
    }
    static const QHash<QString, QString> images{{QStringLiteral("image/png"), QStringLiteral("png")},
                                                {QStringLiteral("image/jpeg"), QStringLiteral("jpg")},
                                                {QStringLiteral("image/gif"), QStringLiteral("gif")},
                                                {QStringLiteral("image/webp"), QStringLiteral("webp")},
                                                {QStringLiteral("image/bmp"), QStringLiteral("bmp")},
                                                {QStringLiteral("image/x-icon"), QStringLiteral("ico")},
                                                {QStringLiteral("image/vnd.microsoft.icon"), QStringLiteral("ico")}};
    return images.value(type, QStringLiteral("bin"));
}

QByteArray httpDisplayBody(HttpBodyKind kind, const QByteArray& body) {
    if (kind != HttpBodyKind::Json) {
        return body;
    }
    JsonFormatOptions options;
    options.indentWidth = kJsonIndent;
    const std::optional<QString> formatted = formatJson(QString::fromUtf8(body), options);
    return formatted ? formatted->toUtf8() : body;
}

QString httpHistoryDirectory(const QString& configDirectory, const QString& projectRoot) {
    const QString project = projectRoot.isEmpty() ? QStringLiteral("default") : projectGroup(projectRoot);
    return QDir(configDirectory).filePath(QStringLiteral("httpRequests/") + project);
}

QList<HttpHistoryEntry> readHttpHistory(const QString& directory) {
    QFile file(QDir(directory).filePath(QString::fromLatin1(kIndexFile)));
    if (file.size() > kMaxIndexBytes || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QList<HttpHistoryEntry> entries;
    for (const QJsonValue& value : QJsonDocument::fromJson(file.readAll()).array()) {
        if (value.isObject()) {
            entries.append(entryFromJson(value.toObject()));
        }
    }
    return entries;
}

QString appendHttpHistory(const QString& directory, HttpHistoryEntry* entry, const QByteArray& body, int limit) {
    // 同時完成的兩個請求不能交錯改寫索引 / Two requests finishing together must not interleave index writes.
    static QMutex mutex;
    const QMutexLocker lock(&mutex);
    // 傳進來的 bodyFile 是副檔名；存好後才換成檔名 / The bodyFile passed in is the extension; it becomes the file name once
    // stored.
    const QString extension = entry->bodyFile;
    entry->bodyFile.clear();
    entry->url = maskedHttpUrl(entry->url);
    entry->requestHeaders = maskedHttpHeaders(entry->requestHeaders);
    entry->responseHeaders = maskedHttpHeaders(entry->responseHeaders);
    const QDir dir(directory);
    if (!QDir().mkpath(directory)) {
        return translate("Cannot create the folder %1.").arg(QDir::toNativeSeparators(directory));
    }
    if (!body.isEmpty()) {
        const QString name = uniqueBodyName(dir, *entry, isPlainFileName(extension) ? extension : QString());
        if (const QString error = writeFileReplacing(dir.filePath(name), body); !error.isEmpty()) {
            return error;
        }
        entry->bodyFile = name;
    }
    QList<HttpHistoryEntry> entries = readHttpHistory(directory);
    entries.prepend(*entry);
    while (entries.size() > qMax(1, limit)) {
        const HttpHistoryEntry dropped = entries.takeLast();
        if (isPlainFileName(dropped.bodyFile)) {
            QFile::remove(dir.filePath(dropped.bodyFile));
        }
    }
    return writeIndex(dir, entries);
}

QString httpExchangeText(const HttpHistoryEntry& entry, const QString& body) {
    QStringList lines{QStringLiteral("### ") + entry.title, entry.method + u' ' + entry.url};
    appendHeaders(lines, entry.requestHeaders);
    lines.append(QString());
    for (const QString& note : entry.notes) {
        lines.append(QStringLiteral("# ") + note);
    }
    if (!entry.error.isEmpty()) {
        lines.append(QStringLiteral("# ") + entry.error);
    }
    if (!entry.statusLine.isEmpty()) {
        lines.append(entry.statusLine);
        appendHeaders(lines, entry.responseHeaders);
        lines.append(QString());
        lines.append(body);
    }
    return lines.join(u'\n');
}

}  // namespace je
