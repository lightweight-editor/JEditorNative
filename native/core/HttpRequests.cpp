#include "core/HttpRequests.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUrl>
#include <QUuid>

#include <optional>

namespace je {

namespace {

constexpr qint64 kMaxEnvironmentBytes = qint64{1} * 1024 * 1024;
// {{$randomInt}} 和 PyCharm 一樣是 0 到 1000 / {{$randomInt}} runs from 0 to 1000, as in PyCharm.
constexpr int kRandomIntBound = 1001;
constexpr char kSharedEnvironment[] = "$shared";

QString tr(const char* text) {
    return QCoreApplication::translate("HttpRequests", text);
}

const QStringList& httpMethods() {
    static const QStringList methods{QStringLiteral("GET"),   QStringLiteral("POST"),    QStringLiteral("PUT"),
                                     QStringLiteral("DELETE"), QStringLiteral("PATCH"),  QStringLiteral("HEAD"),
                                     QStringLiteral("OPTIONS"), QStringLiteral("TRACE"), QStringLiteral("CONNECT")};
    return methods;
}

bool isComment(const QString& trimmed) {
    return trimmed.startsWith(u'#') || trimmed.startsWith(QLatin1String("//"));
}

QString commentText(const QString& trimmed) {
    return trimmed.mid(trimmed.startsWith(u'#') ? 1 : 2).trimmed();
}

// "> {% … %}"、"> 檔案.js" 與 ">> 檔案" 都是 PyCharm 的回應處理；這裡只支援第一種
// "> {% … %}", "> file.js" and ">> file" are PyCharm's response handling; only the first is supported here.
bool isHandlerLine(const QString& trimmed) {
    return trimmed.startsWith(u'>');
}

bool isIncludeLine(const QString& trimmed) {
    return trimmed.size() > 1 && trimmed.at(0) == u'<' && trimmed.at(1).isSpace();
}

bool isInside(const QString& path, const QString& root) {
#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity kCase = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity kCase = Qt::CaseSensitive;
#endif
    if (root.isEmpty()) {
        return false;
    }
    return path.compare(root, kCase) == 0 || path.startsWith(root.endsWith(u'/') ? root : root + u'/', kCase);
}

/// 一段請求（兩個 ### 之間）的逐行解析 / Line-by-line parsing of one block between ### separators.
class BlockParser {
public:
    BlockParser(HttpFile& file, int firstLine, const QString& title) : file_(file) {
        block_.firstLine = firstLine;
        block_.name = title;
    }

    void feed(const QString& line, int number) {
        switch (stage_) {
        case Stage::Preamble: preamble(line, number); return;
        case Stage::Url:
            if (!line.trimmed().isEmpty() && line.front().isSpace()) {
                // 縮排的下一行接在網址後面（查詢參數分行寫）/ An indented line continues the URL (query parameters).
                block_.url += line.trimmed();
                return;
            }
            stage_ = Stage::Headers;
            headerLine(line);
            return;
        case Stage::Headers: headerLine(line); return;
        case Stage::Body: bodyLine(line); return;
        case Stage::Handler:
            handlerLine(line);
            return;
        }
    }

    void finish(int lastLine) {
        block_.lastLine = lastLine;
        QStringList& body = block_.bodyLines;
        while (!body.isEmpty() && body.last().trimmed().isEmpty()) {
            body.removeLast();
        }
        while (!body.isEmpty() && body.first().trimmed().isEmpty()) {
            body.removeFirst();
        }
        if (block_.requestLine >= 0) {
            file_.requests.append(block_);
        }
    }

private:
    enum class Stage { Preamble, Url, Headers, Body, Handler };

    void preamble(const QString& line, int number) {
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty()) {
            return;
        }
        if (isComment(trimmed)) {
            applyTag(commentText(trimmed));
            return;
        }
        static const QRegularExpression variable(QStringLiteral(R"(^@([A-Za-z_][\w.-]*)\s*=\s*(.*)$)"));
        if (const QRegularExpressionMatch match = variable.match(trimmed); match.hasMatch()) {
            file_.variables.insert(match.captured(1), match.captured(2).trimmed());
            return;
        }
        block_.requestLine = number;
        parseRequestLine(trimmed);
        stage_ = Stage::Url;
    }

    void applyTag(const QString& comment) {
        static const QRegularExpression name(QStringLiteral(R"(^@name(?:\s*=\s*|\s+)(\S.*)$)"));
        if (const QRegularExpressionMatch match = name.match(comment); match.hasMatch()) {
            block_.name = match.captured(1).trimmed();
        } else if (comment == QLatin1String("@no-redirect")) {
            block_.noRedirect = true;
        }
    }

    void parseRequestLine(const QString& trimmed) {
        static const QRegularExpression spaces(QStringLiteral(R"(\s+)"));
        QStringList parts = trimmed.split(spaces, Qt::SkipEmptyParts);
        if (!parts.isEmpty() && httpMethods().contains(parts.first())) {
            block_.method = parts.takeFirst();
        }
        if (parts.size() >= 2 && parts.last().startsWith(QLatin1String("HTTP/"))) {
            block_.httpVersion = parts.takeLast();
        }
        block_.url = parts.join(u' ');
    }

    void headerLine(const QString& line) {
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty()) {
            stage_ = Stage::Body;
            return;
        }
        if (isHandlerLine(trimmed)) {
            startHandler(trimmed);
            return;
        }
        if (isComment(trimmed)) {
            return;
        }
        const qsizetype colon = trimmed.indexOf(u':');
        if (colon > 0) {
            block_.headers.append({trimmed.left(colon).trimmed(), trimmed.mid(colon + 1).trimmed()});
            return;
        }
        stage_ = Stage::Body;
        bodyLine(line);
    }

    void bodyLine(const QString& line) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1String("<>"))) {
            return;  // 上一次回應的參照 / A reference to an earlier response.
        }
        if (isHandlerLine(trimmed)) {
            startHandler(trimmed);
            return;
        }
        block_.bodyLines.append(line);
    }

    void startHandler(const QString& trimmed) {
        const qsizetype open = trimmed.indexOf(QLatin1String("{%"));
        if (open < 0) {
            block_.hasFileHandler = true;
            stage_ = Stage::Body;
            return;
        }
        stage_ = Stage::Handler;
        handlerLine(trimmed.mid(open + 2));
    }

    void handlerLine(const QString& line) {
        const qsizetype close = line.indexOf(QLatin1String("%}"));
        block_.responseHandler += (close < 0 ? line : line.left(close)) + u'\n';
        if (close >= 0) {
            stage_ = Stage::Body;
        }
    }

    HttpFile& file_;
    HttpRequestBlock block_;
    Stage stage_ = Stage::Preamble;
};

std::optional<QString> dynamicValue(const QString& name) {
    if (name == QLatin1String("$uuid") || name == QLatin1String("$random.uuid")) {
        return QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    if (name == QLatin1String("$timestamp")) {
        return QString::number(QDateTime::currentSecsSinceEpoch());
    }
    if (name == QLatin1String("$isoTimestamp")) {
        return QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    }
    if (name == QLatin1String("$randomInt") || name == QLatin1String("$random.integer")) {
        return QString::number(QRandomGenerator::global()->bounded(kRandomIntBound));
    }
    return std::nullopt;
}

std::optional<QString> scalarText(const QJsonValue& value) {
    switch (value.type()) {
    case QJsonValue::String: return value.toString();
    case QJsonValue::Bool: return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    // QVariant 給最短的十進位寫法，8080 不會變成 8080.0 / QVariant gives the shortest decimal, so 8080 stays 8080.
    case QJsonValue::Double: return value.toVariant().toString();
    default: return std::nullopt;
    }
}

void mergeEnvironmentJson(const QByteArray& json, const QString& fileName, HttpEnvironments& out) {
    if (json.trimmed().isEmpty()) {
        return;
    }
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        out.errors.append(QStringLiteral("%1: %2").arg(fileName, error.error != QJsonParseError::NoError
                                                                     ? error.errorString()
                                                                     : tr("expected an object of environments")));
        return;
    }
    const QJsonObject environments = document.object();
    for (auto environment = environments.begin(); environment != environments.end(); ++environment) {
        if (!environment.value().isObject()) {
            continue;
        }
        QHash<QString, QString>& values = out.values[environment.key()];
        const QJsonObject variables = environment.value().toObject();
        for (auto variable = variables.begin(); variable != variables.end(); ++variable) {
            if (const std::optional<QString> text = scalarText(variable.value())) {
                values.insert(variable.key(), *text);
            }
        }
    }
}

QByteArray readSmallFile(const QString& path, qint64 limit, QString* error) {
    QFile file(path);
    if (!file.exists()) {
        return {};
    }
    if (file.size() > limit || !file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(),
                                              file.size() > limit ? tr("file is too large") : file.errorString());
        return {};
    }
    return file.readAll();
}

std::optional<QByteArray> readInclude(const QString& reference, const QString& filePath, const QString& projectRoot,
                                      QString* error) {
    const QString base = QFileInfo(filePath).absolutePath();
    const QFileInfo target(QDir(base).absoluteFilePath(reference));
    const QString canonical = target.canonicalFilePath();
    const QString project = projectRoot.isEmpty() ? QString() : QFileInfo(projectRoot).canonicalFilePath();
    const QString folder = QFileInfo(base).canonicalFilePath();
    if (canonical.isEmpty() || !target.isFile()) {
        *error = tr("The body file %1 was not found.").arg(reference);
        return std::nullopt;
    }
    // 只讀專案或請求檔資料夾裡的檔案，請求檔不能把任意檔案送出去
    // Only files inside the project or the request file's folder; a request file cannot send arbitrary files away.
    if (!isInside(canonical, project) && !isInside(canonical, folder)) {
        *error = tr("The body file %1 is outside the project.").arg(reference);
        return std::nullopt;
    }
    QString readError;
    QByteArray bytes = readSmallFile(canonical, kHttpMaxBodyBytes, &readError);
    if (!readError.isEmpty()) {
        *error = readError;
        return std::nullopt;
    }
    return bytes;
}

bool hasLineBreak(const QString& text) {
    return text.contains(u'\n') || text.contains(u'\r');
}

void prepareUrl(const HttpRequestBlock& block, const QHash<QString, QString>& variables, PreparedHttpRequest& out) {
    out.url = substituteHttpVariables(block.url, variables, &out.unresolved).trimmed();
    if (!out.url.contains(QLatin1String("://"))) {
        out.url.prepend(QLatin1String("http://"));
    }
    static const QRegularExpression whitespace(QStringLiteral(R"(\s)"));
    const QString scheme = QUrl(out.url).scheme().toLower();
    if (out.url.contains(whitespace) || (scheme != QLatin1String("http") && scheme != QLatin1String("https"))) {
        out.error = tr("Only http and https URLs without spaces can be sent: %1").arg(out.url);
    }
}

void prepareBody(const HttpRequestBlock& block, const QHash<QString, QString>& variables, const QString& filePath,
                 const QString& projectRoot, PreparedHttpRequest& out) {
    const bool multipart = httpHeaderValue(out.headers, QStringLiteral("Content-Type"))
                               .startsWith(QLatin1String("multipart/"), Qt::CaseInsensitive);
    // 多部分本文的界線需要 CRLF / Multipart boundaries need CRLF.
    const QByteArray newline = multipart ? QByteArrayLiteral("\r\n") : QByteArrayLiteral("\n");
    for (qsizetype i = 0; i < block.bodyLines.size(); ++i) {
        if (i > 0) {
            out.body += newline;
        }
        const QString& line = block.bodyLines.at(i);
        const QString trimmed = line.trimmed();
        if (!isIncludeLine(trimmed)) {
            out.body += substituteHttpVariables(line, variables, &out.unresolved).toUtf8();
        } else if (const auto bytes = readInclude(substituteHttpVariables(trimmed.mid(1).trimmed(), variables, &out.unresolved),
                                                  filePath, projectRoot, &out.error)) {
            out.body += *bytes;
        } else {
            return;
        }
        if (out.body.size() > kHttpMaxBodyBytes) {
            out.error = tr("The request body is larger than 10 MB.");
            return;
        }
    }
    out.hasBody = !block.bodyLines.isEmpty();
}

}  // namespace

bool isHttpRequestFile(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix == QLatin1String("http") || suffix == QLatin1String("rest");
}

HttpFile parseHttpFile(const QString& text) {
    HttpFile file;
    QStringList lines = text.split(u'\n');
    std::optional<BlockParser> parser;
    parser.emplace(file, 0, QString());
    for (qsizetype i = 0; i < lines.size(); ++i) {
        QString& line = lines[i];
        if (line.endsWith(u'\r')) {
            line.chop(1);
        }
        const int number = static_cast<int>(i);
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1String("###"))) {
            parser->finish(number - 1);
            parser.emplace(file, number, trimmed.mid(3).trimmed());
            continue;
        }
        parser->feed(line, number);
    }
    parser->finish(static_cast<int>(lines.size()) - 1);
    return file;
}

int httpRequestAtLine(const HttpFile& file, int line) {
    for (qsizetype i = 0; i < file.requests.size(); ++i) {
        const HttpRequestBlock& request = file.requests.at(i);
        if (line >= request.firstLine && line <= request.lastLine) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

QString httpRequestTitle(const HttpRequestBlock& request) {
    return request.name.isEmpty() ? request.method + u' ' + request.url : request.name;
}

QString substituteHttpVariables(const QString& text, const QHash<QString, QString>& values, QStringList* unresolved) {
    static const QRegularExpression pattern(QStringLiteral(R"(\{\{\s*([^{}\s]+)\s*\}\})"));
    QString result;
    qsizetype last = 0;
    for (QRegularExpressionMatchIterator it = pattern.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        result += QStringView(text).mid(last, match.capturedStart() - last);
        const QString name = match.captured(1);
        std::optional<QString> value = name.startsWith(u'$') ? dynamicValue(name) : std::nullopt;
        if (!value && values.contains(name)) {
            value = values.value(name);
        }
        if (value) {
            result += *value;
        } else {
            result += match.captured(0);
            if (unresolved != nullptr && !unresolved->contains(name)) {
                unresolved->append(name);
            }
        }
        last = match.capturedEnd();
    }
    result += QStringView(text).mid(last);
    return result;
}

HttpEnvironments parseHttpEnvironments(const QByteArray& publicJson, const QByteArray& privateJson) {
    HttpEnvironments environments;
    mergeEnvironmentJson(publicJson, QString::fromLatin1(kHttpEnvironmentFile), environments);
    mergeEnvironmentJson(privateJson, QString::fromLatin1(kHttpPrivateEnvironmentFile), environments);
    for (auto it = environments.values.cbegin(); it != environments.values.cend(); ++it) {
        if (it.key() != QLatin1String(kSharedEnvironment)) {
            environments.names.append(it.key());
        }
    }
    environments.names.sort(Qt::CaseInsensitive);
    return environments;
}

QStringList httpEnvironmentFolders(const QString& filePath, const QString& projectRoot) {
    const QString folder = QDir::cleanPath(QFileInfo(filePath).absolutePath());
    const QString root = projectRoot.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(projectRoot).absoluteFilePath());
    QStringList folders;
    if (!isInside(folder, root)) {
        folders.append(folder);
        if (!root.isEmpty()) {
            folders.append(root);
        }
        return folders;
    }
    // 只是字串運算，不碰磁碟 / String work only; the disk is not touched.
    for (QString current = folder;;) {
        folders.append(current);
        const QString parent = QFileInfo(current).path();
        if (!isInside(parent, root) || parent == current) {
            break;
        }
        current = parent;
    }
    return folders;
}

HttpEnvironments loadHttpEnvironments(const QString& filePath, const QString& projectRoot) {
    for (const QString& folder : httpEnvironmentFolders(filePath, projectRoot)) {
        const QDir dir(folder);
        const QString publicPath = dir.filePath(QString::fromLatin1(kHttpEnvironmentFile));
        const QString privatePath = dir.filePath(QString::fromLatin1(kHttpPrivateEnvironmentFile));
        if (!QFileInfo::exists(publicPath) && !QFileInfo::exists(privatePath)) {
            continue;
        }
        QString publicError;
        QString privateError;
        const QByteArray publicJson = readSmallFile(publicPath, kMaxEnvironmentBytes, &publicError);
        const QByteArray privateJson = readSmallFile(privatePath, kMaxEnvironmentBytes, &privateError);
        HttpEnvironments environments = parseHttpEnvironments(publicJson, privateJson);
        for (const QString& error : {publicError, privateError}) {
            if (!error.isEmpty()) {
                environments.errors.append(error);
            }
        }
        return environments;
    }
    return {};
}

QHash<QString, QString> httpVariablesFor(const HttpEnvironments& environments, const QString& environment,
                                         const QHash<QString, QString>& fileVariables) {
    QHash<QString, QString> result = environments.values.value(QString::fromLatin1(kSharedEnvironment));
    const QHash<QString, QString> chosen = environments.values.value(environment);
    for (auto it = chosen.cbegin(); it != chosen.cend(); ++it) {
        result.insert(it.key(), it.value());
    }
    // 檔案裡的變數可以引用環境變數，例如 @api = {{host}}/api
    // A file variable may refer to environment variables, as in @api = {{host}}/api.
    const QHash<QString, QString> environmentOnly = result;
    for (auto it = fileVariables.cbegin(); it != fileVariables.cend(); ++it) {
        result.insert(it.key(), substituteHttpVariables(it.value(), environmentOnly));
    }
    return result;
}

PreparedHttpRequest prepareHttpRequest(const HttpRequestBlock& block, const QHash<QString, QString>& variables,
                                       const QString& filePath, const QString& projectRoot) {
    PreparedHttpRequest out;
    out.title = httpRequestTitle(block);
    out.method = block.method;
    out.httpVersion = block.httpVersion;
    out.followRedirects = !block.noRedirect;
    prepareUrl(block, variables, out);
    for (const HttpHeaderLine& header : block.headers) {
        const HttpHeaderLine line{substituteHttpVariables(header.name, variables, &out.unresolved),
                                  substituteHttpVariables(header.value, variables, &out.unresolved)};
        // 變數值裡的換行會變成另一個標頭，不送 / A line break inside a value would forge another header.
        if (hasLineBreak(line.name) || hasLineBreak(line.value)) {
            out.error = tr("The header %1 contains a line break.").arg(header.name);
        }
        out.headers.append(line);
    }
    out.responseHandler = block.responseHandler;
    if (block.hasFileHandler) {
        out.warnings.append(tr("\"> file\" and \">> file\" response handlers are not supported and were skipped."));
    }
    if (out.error.isEmpty()) {
        prepareBody(block, variables, filePath, projectRoot, out);
    }
    if (!out.unresolved.isEmpty()) {
        out.warnings.append(tr("Unresolved variables: %1").arg(out.unresolved.join(QStringLiteral(", "))));
    }
    return out;
}

}  // namespace je
