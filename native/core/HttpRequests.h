#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// PyCharm HTTP Client 的 .http／.rest 檔：解析、變數、環境檔、curl 參數與回應紀錄。全部是純邏輯（只用 QtCore），
/// 讀寫檔案的函式要在工作執行緒上呼叫。送出請求的是外部的 curl，編輯器不載入網路模組。
/// PyCharm's HTTP Client .http / .rest files: parsing, variables, environment files, curl arguments and the response
/// history. Pure logic on QtCore only; the functions that touch files run on worker threads. The request itself is
/// sent by an external curl, so the editor loads no network module.

inline constexpr char kHttpEnvironmentFile[] = "http-client.env.json";
inline constexpr char kHttpPrivateEnvironmentFile[] = "http-client.private.env.json";
/// 回應紀錄每個專案保留的筆數（和 PyCharm 一樣 50 筆）/ Responses kept per project, 50 as in PyCharm.
inline constexpr int kHttpHistoryLimit = 50;
/// 回應本文與引入的請求本文的上限 / The cap on a response body and on an included request body file.
inline constexpr qsizetype kHttpMaxBodyBytes = qsizetype{10} * 1024 * 1024;
/// curl 的 --max-time（秒）/ curl's --max-time, in seconds.
inline constexpr int kHttpMaxTimeSeconds = 60;

struct HttpHeaderLine {
    QString name;
    QString value;
    bool operator==(const HttpHeaderLine&) const = default;
};

/// 檔案裡的一個請求（未代換變數）。行號從 0 起算。
/// One request of the file, variables not yet substituted. Lines are 0-based.
struct HttpRequestBlock {
    /// # @name 或 ### 後面的標題 / From # @name or the title after ###.
    QString name;
    QString method = QStringLiteral("GET");
    QString url;
    QString httpVersion;
    QList<HttpHeaderLine> headers;
    /// 本文的每一行，含 "< ./檔案" 引入行 / The body lines, "< ./file" includes among them.
    QStringList bodyLines;
    bool noRedirect = false;
    /// "> {% … %}" 的內容，見 core/HttpHandlers / The contents of "> {% … %}", see core/HttpHandlers.
    QString responseHandler;
    /// 有 "> 檔案.js" 或 ">> 檔案"（不支援，會略過）/ Has "> file.js" or ">> file", which are skipped.
    bool hasFileHandler = false;
    int firstLine = 0;
    int requestLine = -1;
    int lastLine = 0;
};

struct HttpFile {
    QList<HttpRequestBlock> requests;
    /// 檔案裡的 "@name = value" 變數 / The file's "@name = value" variables.
    QHash<QString, QString> variables;
};

bool isHttpRequestFile(const QString& path);
HttpFile parseHttpFile(const QString& text);
/// 這一行所在請求的索引，不在任何請求裡（或該段沒有請求行）時為 -1。
/// The index of the request that holds a line, or -1 when none does (or that block has no request line).
int httpRequestAtLine(const HttpFile& file, int line);
/// 給人看的請求名稱 / The request's name for people.
QString httpRequestTitle(const HttpRequestBlock& request);

/// 代換 {{變數}} 與 {{$uuid}}、{{$timestamp}}、{{$isoTimestamp}}、{{$randomInt}}；找不到的保持原樣並記在 unresolved。
/// Substitute {{variables}} and {{$uuid}}, {{$timestamp}}, {{$isoTimestamp}}, {{$randomInt}}; unknown ones stay as
/// written and are listed in unresolved.
QString substituteHttpVariables(const QString& text, const QHash<QString, QString>& values, QStringList* unresolved = nullptr);

/// 環境檔的內容：每個環境的變數（私有檔蓋過公開檔），"$shared" 是所有環境共用的。
/// The environment files: each environment's variables (the private file over the public one); "$shared" is common.
struct HttpEnvironments {
    QStringList names;
    QHash<QString, QHash<QString, QString>> values;
    QStringList errors;
};

HttpEnvironments parseHttpEnvironments(const QByteArray& publicJson, const QByteArray& privateJson);
/// 找環境檔的資料夾：從請求檔所在處往上到專案根目錄；專案外的檔案（例如 scratch）先看自己的資料夾再看專案根目錄。
/// The folders searched for environment files: from the request file's folder up to the project root; a file outside
/// the project (a scratch file, say) tries its own folder and then the project root.
QStringList httpEnvironmentFolders(const QString& filePath, const QString& projectRoot);
/// 讀取最近的一組環境檔（檔案 I/O，工作執行緒）/ Read the nearest pair of environment files (file I/O, worker thread).
HttpEnvironments loadHttpEnvironments(const QString& filePath, const QString& projectRoot);
/// 請求可用的變數：$shared，再蓋上所選環境，再蓋上檔案裡的變數。
/// The variables a request sees: $shared, overlaid by the chosen environment, overlaid by the file's variables.
QHash<QString, QString> httpVariablesFor(const HttpEnvironments& environments, const QString& environment,
                                         const QHash<QString, QString>& fileVariables);

/// 代換好、可以送出的請求 / A request with variables substituted, ready to send.
struct PreparedHttpRequest {
    QString title;
    QString method;
    QString url;
    QString httpVersion;
    QList<HttpHeaderLine> headers;
    QByteArray body;
    bool hasBody = false;
    bool followRedirects = true;
    QString responseHandler;
    QStringList unresolved;
    QStringList warnings;
    /// 不能送出的原因（例如引入的檔案在專案外）/ Why it cannot be sent, such as an include outside the project.
    QString error;
};

/// 代換變數並讀入 "< 檔案" 引入的本文（檔案 I/O，工作執行緒）。引入的檔案必須在專案或請求檔的資料夾裡。
/// Substitute variables and read "< file" body includes (file I/O, worker thread). Included files must lie inside the
/// project or the request file's folder.
PreparedHttpRequest prepareHttpRequest(const HttpRequestBlock& block, const QHash<QString, QString>& variables,
                                       const QString& filePath, const QString& projectRoot);

/// curl 的參數（不含 curl 本身）。網址與標頭各自是獨立參數，本文從標準輸入讀（--data-binary @-），不出現在命令列。
/// curl's arguments, without curl itself. The URL and headers are separate arguments and the body is read from
/// standard input (--data-binary @-), so it never appears on the command line.
QStringList httpCurlArguments(const PreparedHttpRequest& request);
/// 含有憑證的標頭（Authorization、Cookie、token 之類）/ A header that carries credentials (Authorization, Cookie, tokens).
bool isSensitiveHttpHeader(const QString& name);
QList<HttpHeaderLine> maskedHttpHeaders(const QList<HttpHeaderLine>& headers);
/// 網址裡的密碼換成 **** / The URL with any password replaced by ****.
QString maskedHttpUrl(const QString& url);
/// 顯示用的命令列：憑證標頭的值與網址密碼遮住 / The command line for display, with credential headers and URL passwords masked.
QString httpDisplayCommand(const QString& program, const QStringList& arguments);

struct HttpResponseData {
    QString httpVersion;
    int status = 0;
    QString reason;
    QList<HttpHeaderLine> headers;
    QByteArray body;
    QString statusLine() const;
};

/// 解析 curl --include 的輸出；跳過 1xx、轉址與代理伺服器的回應標頭，只留最後一個回應。
/// Parse curl --include output, skipping 1xx, redirect and proxy-tunnel header blocks to keep the final response.
std::optional<HttpResponseData> parseCurlResponse(const QByteArray& output);
QString httpHeaderValue(const QList<HttpHeaderLine>& headers, const QString& name);

enum class HttpBodyKind { Json, Xml, Html, Text, Image, Binary };
HttpBodyKind httpBodyKind(const QString& contentType, const QByteArray& body);
/// 存檔用的副檔名 / The file extension the body is stored under.
QString httpBodyExtension(HttpBodyKind kind, const QString& contentType);
/// 顯示與存檔用的本文：JSON 重新排版，其餘不變 / The body to show and store: JSON reformatted, the rest unchanged.
QByteArray httpDisplayBody(HttpBodyKind kind, const QByteArray& body);

struct HttpHistoryEntry {
    QDateTime time;
    QString title;
    QString method;
    QString url;
    QString statusLine;
    int status = 0;
    qint64 durationMs = 0;
    qint64 size = 0;
    /// 紀錄資料夾裡的本文檔名 / The body's file name inside the history folder.
    QString bodyFile;
    QString error;
    QStringList notes;
    QList<HttpHeaderLine> requestHeaders;
    QList<HttpHeaderLine> responseHeaders;
};

/// 回應紀錄的資料夾，在編輯器自己的設定資料夾裡，不在專案中 / The history folder, in the editor's own settings
/// folder rather than in the project.
QString httpHistoryDirectory(const QString& configDirectory, const QString& projectRoot);
/// 讀取紀錄，新的在前（檔案 I/O，工作執行緒）/ Read the history, newest first (file I/O, worker thread).
QList<HttpHistoryEntry> readHttpHistory(const QString& directory);
/// 存一筆回應：本文寫成自己的檔案，標頭中的憑證遮住，超過上限的舊紀錄連同本文刪除。成功時 entry->bodyFile 設好。
/// Store one response: the body goes to its own file, credential headers are masked and entries beyond the limit are
/// removed with their bodies. Pass the body's extension in entry->bodyFile; on success it holds the stored file's
/// name. Returns an error message, empty on success.
QString appendHttpHistory(const QString& directory, HttpHistoryEntry* entry, const QByteArray& body,
                          int limit = kHttpHistoryLimit);
/// 一筆紀錄的文字：請求、狀態、標頭與本文 / One entry as text: request, status, headers and body.
QString httpExchangeText(const HttpHistoryEntry& entry, const QString& body);

}  // namespace je
