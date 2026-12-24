#include "core/HttpHandlers.h"
#include "core/HttpRequests.h"
#include "core/LanguageServers.h"
#include "ui/CodeEditor.h"
#include "ui/HttpClient.h"
#include "ui/HttpClientPanel.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QUuid>
#include <QtTest>

namespace {

constexpr int kExchangeTimeoutMs = 30000;
constexpr char kFakeCurlLog[] = "JEDITOR_TEST_FAKE_CURL";

/// 測試程式自己充當 curl：記下參數，傳回固定的回應，不碰網路。
/// The test program stands in for curl: it logs its arguments and answers with a fixed response, off the network.
int runAsCurl(const QStringList& arguments) {
    QFile log(qEnvironmentVariable(kFakeCurlLog));
    if (!log.open(QIODevice::WriteOnly | QIODevice::Append)) {
        return 1;
    }
    log.write(arguments.join(u'\t').toUtf8() + '\n');
    QFile out;
    const QByteArray body = R"({"access": {"token": "s3cret-value"}, "items": [{"id": 41}]})";
    const bool written = out.open(stdout, QIODevice::WriteOnly)
                         && out.write("HTTP/1.1 200 OK\nContent-Type: application/json\nX-Next: 7\n\n" + body) > 0;
    return written ? 0 : 1;
}

je::HttpResponseData sampleResponse() {
    je::HttpResponseData response;
    response.status = 201;
    response.headers = {{"Content-Type", "application/json"}, {"X-Token", "from-header"}};
    response.body = R"({"id": 9007199254740993, "ratio": 1.5, "ok": true, "none": null, "text": "a b",
                       "user": {"first-name": "Ann"}, "items": [{"id": "x1"}, {"id": "x2"}]})";
    return response;
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

const char kSample[] = "@base = https://api.example.com\n"
                       "# @name list users\n"
                       "GET {{base}}/users\n"
                       "    ?page=1\n"
                       "    &size=20\n"
                       "Accept: application/json\n"
                       "\n"
                       "### Create\n"
                       "// @no-redirect\n"
                       "POST https://api.example.com/users HTTP/1.1\n"
                       "Content-Type: application/json\n"
                       "Authorization: Bearer {{token}}\n"
                       "\n"
                       "{\"name\": \"{{name}}\"}\n"
                       "\n"
                       "> {%\n"
                       "client.global.set(\"id\", response.body.id);\n"
                       "%}\n"
                       "\n"
                       "###\n"
                       "https://example.com/plain\n";

je::PreparedHttpRequest sampleRequest() {
    je::PreparedHttpRequest request;
    request.title = "Create";
    request.method = "POST";
    request.url = "https://user:secret@example.com/a?access_token=abc&page=2";
    request.headers = {{"Authorization", "Bearer abc"}, {"Cookie", "sid=1"}, {"Accept", "text/plain"}};
    request.body = "top secret body";
    request.hasBody = true;
    return request;
}

QString systemCurl() {
#ifdef Q_OS_WIN
    const QString system = QDir(qEnvironmentVariable("SystemRoot", "C:/Windows")).filePath("System32/curl.exe");
    if (QFileInfo(system).isFile()) {
        return system;
    }
#endif
    return QStandardPaths::findExecutable("curl");
}

}  // namespace

class TestHttpRequests : public QObject {
    Q_OBJECT

private slots:
    void requestsAreSplitAndParsed() {
        const je::HttpFile file = je::parseHttpFile(kSample);
        QCOMPARE(file.requests.size(), 3);
        QCOMPARE(file.variables.value("base"), QString("https://api.example.com"));
        const je::HttpRequestBlock& list = file.requests.at(0);
        QCOMPARE(list.name, QString("list users"));
        QCOMPARE(list.method, QString("GET"));
        QCOMPARE(list.url, QString("{{base}}/users?page=1&size=20"));
        QCOMPARE(list.requestLine, 2);
        QCOMPARE(list.headers.size(), 1);
        QVERIFY(list.bodyLines.isEmpty());
        const je::HttpRequestBlock& create = file.requests.at(1);
        QCOMPARE(create.name, QString("Create"));
        QCOMPARE(create.httpVersion, QString("HTTP/1.1"));
        QVERIFY(create.noRedirect);
        QCOMPARE(create.responseHandler.trimmed(), QString("client.global.set(\"id\", response.body.id);"));
        QVERIFY(!create.hasFileHandler && list.responseHandler.isEmpty());
        QCOMPARE(create.bodyLines, QStringList{"{\"name\": \"{{name}}\"}"});
        const je::HttpRequestBlock& plain = file.requests.at(2);
        QCOMPARE(plain.method, QString("GET"));
        QCOMPARE(plain.url, QString("https://example.com/plain"));
        QCOMPARE(je::httpRequestTitle(plain), QString("GET https://example.com/plain"));
        QCOMPARE(je::httpRequestAtLine(file, 4), 0);
        QCOMPARE(je::httpRequestAtLine(file, 13), 1);
        QCOMPARE(je::httpRequestAtLine(file, 20), 2);
    }

    void filesAreRecognised() {
        QVERIFY(je::isHttpRequestFile("C:/p/api.http"));
        QVERIFY(je::isHttpRequestFile("C:/p/api.REST"));
        QVERIFY(!je::isHttpRequestFile("C:/p/readme.rst"));
        QCOMPARE(je::languageIdForPath("C:/p/api.http"), QString("http"));
        QCOMPARE(je::languageIdForPath("C:/p/api.rest"), QString("http"));
    }

    void variablesAreSubstituted() {
        QStringList unresolved;
        const QString text = je::substituteHttpVariables("{{ host }}/{{missing}}/{{missing}}", {{"host", "h"}}, &unresolved);
        QCOMPARE(text, QString("h/{{missing}}/{{missing}}"));
        QCOMPARE(unresolved, QStringList{"missing"});
        const QString uuid = je::substituteHttpVariables("{{$uuid}}", {});
        QVERIFY(!QUuid::fromString(uuid).isNull());
        bool number = false;
        QVERIFY(je::substituteHttpVariables("{{$timestamp}}", {}).toLongLong(&number) > 0 && number);
        const int random = je::substituteHttpVariables("{{$randomInt}}", {}).toInt(&number);
        QVERIFY(number && random >= 0 && random <= 1000);
    }

    void environmentsMergeThePrivateFile() {
        const je::HttpEnvironments environments = je::parseHttpEnvironments(
            R"({"dev": {"host": "dev.local", "port": 8080, "debug": true}, "prod": {"host": "prod"}, "$shared": {"v": "1"}})",
            R"({"dev": {"token": "private-token", "host": "override"}})");
        QCOMPARE(environments.names, (QStringList{"dev", "prod"}));
        QVERIFY(environments.errors.isEmpty());
        const QHash<QString, QString> variables = je::httpVariablesFor(environments, "dev", {{"api", "{{host}}/api"}});
        QCOMPARE(variables.value("host"), QString("override"));
        QCOMPARE(variables.value("port"), QString("8080"));
        QCOMPARE(variables.value("debug"), QString("true"));
        QCOMPARE(variables.value("token"), QString("private-token"));
        QCOMPARE(variables.value("v"), QString("1"));
        QCOMPARE(variables.value("api"), QString("override/api"));
        QVERIFY(!je::parseHttpEnvironments("{broken", {}).errors.isEmpty());
    }

    void environmentFilesAreFoundUpToTheProject() {
        QTemporaryDir root;
        QTemporaryDir scratches;
        QVERIFY(root.isValid() && scratches.isValid());
        const QString project = QDir::cleanPath(root.path());
        const QString scratch = QDir::cleanPath(scratches.path());
        const QString file = project + "/api/v1/users.http";
        QCOMPARE(je::httpEnvironmentFolders(file, project), (QStringList{project + "/api/v1", project + "/api", project}));
        QCOMPARE(je::httpEnvironmentFolders(scratch + "/a.http", project), (QStringList{scratch, project}));
        QVERIFY(writeFile(project + "/http-client.env.json", R"({"dev": {"host": "h"}})"));
        QVERIFY(writeFile(project + "/http-client.private.env.json", R"({"dev": {"token": "t"}})"));
        const je::HttpEnvironments environments = je::loadHttpEnvironments(file, project);
        QCOMPARE(environments.names, QStringList{"dev"});
        QCOMPARE(environments.values.value("dev").value("token"), QString("t"));
    }

    void bodyIncludesStayInsideTheProject() {
        QTemporaryDir root;
        QTemporaryDir outside;
        QVERIFY(root.isValid() && outside.isValid());
        const QString file = QDir(root.path()).filePath("api.http");
        QVERIFY(writeFile(QDir(root.path()).filePath("data/body.json"), "{\"a\": 1}"));
        QVERIFY(writeFile(QDir(outside.path()).filePath("secret.txt"), "secret"));
        je::HttpRequestBlock block = je::parseHttpFile("POST https://x/\nContent-Type: application/json\n\n< ./data/body.json\n").requests.first();
        je::PreparedHttpRequest prepared = je::prepareHttpRequest(block, {}, file, root.path());
        QVERIFY2(prepared.error.isEmpty(), qPrintable(prepared.error));
        QCOMPARE(prepared.body, QByteArray("{\"a\": 1}"));
        QVERIFY(prepared.hasBody);
        const QString escape = QDir(root.path()).relativeFilePath(QDir(outside.path()).filePath("secret.txt"));
        block.bodyLines = {"< " + escape};
        prepared = je::prepareHttpRequest(block, {}, file, root.path());
        QVERIFY(!prepared.error.isEmpty());
        QVERIFY(prepared.body.isEmpty() || !prepared.body.contains("secret"));
    }

    void unsafeRequestsAreRefused() {
        const je::HttpRequestBlock block = je::parseHttpFile("GET {{url}}\nX-Token: {{value}}\n").requests.first();
        je::PreparedHttpRequest prepared = je::prepareHttpRequest(block, {{"url", "https://x/"}, {"value", "a\r\nInjected: 1"}}, "C:/p/a.http", "C:/p");
        QVERIFY(!prepared.error.isEmpty());
        prepared = je::prepareHttpRequest(block, {{"url", "file:///etc/passwd"}, {"value", "v"}}, "C:/p/a.http", "C:/p");
        QVERIFY(!prepared.error.isEmpty());
        prepared = je::prepareHttpRequest(block, {{"url", "example.com/a"}, {"value", "v"}}, "C:/p/a.http", "C:/p");
        QVERIFY(prepared.error.isEmpty());
        QCOMPARE(prepared.url, QString("http://example.com/a"));
        const je::HttpRequestBlock handler = je::parseHttpFile(kSample).requests.at(1);
        prepared = je::prepareHttpRequest(handler, {}, "C:/p/a.http", "C:/p");
        QCOMPARE(prepared.warnings.size(), 1);
        QCOMPARE(prepared.unresolved, (QStringList{"token", "name"}));
        QVERIFY(prepared.responseHandler.contains("client.global.set"));
        // 處理腳本放在檔案裡的寫法不支援，要說明 / Handlers kept in files are not supported, which has to be said.
        for (const char* line : {"> handler.js", ">> answer.json"}) {
            const je::HttpRequestBlock other = je::parseHttpFile(QStringLiteral("GET http://x/\n\n") + line + u'\n').requests.first();
            QVERIFY(other.hasFileHandler && other.responseHandler.isEmpty() && other.bodyLines.isEmpty());
            QCOMPARE(je::prepareHttpRequest(other, {}, "C:/p/a.http", "C:/p").warnings.size(), 1);
        }
    }

    void multipartBodiesUseCrlf() {
        const je::HttpRequestBlock block =
            je::parseHttpFile("POST https://x/\nContent-Type: multipart/form-data; boundary=b\n\n--b\nContent-Disposition: form-data; name=\"a\"\n\n1\n--b--\n")
                .requests.first();
        const je::PreparedHttpRequest prepared = je::prepareHttpRequest(block, {}, "C:/p/a.http", "C:/p");
        QCOMPARE(prepared.body, QByteArray("--b\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\n1\r\n--b--"));
    }

    void curlArgumentsKeepTheBodyOffTheCommandLine() {
        je::PreparedHttpRequest request = sampleRequest();
        const QStringList arguments = je::httpCurlArguments(request);
        QVERIFY(arguments.contains("--include"));
        QVERIFY(arguments.contains("--globoff"));
        QVERIFY(arguments.contains("--location"));
        QCOMPARE(arguments.at(arguments.indexOf("--request") + 1), QString("POST"));
        QCOMPARE(arguments.at(arguments.indexOf("--data-binary") + 1), QString("@-"));
        QCOMPARE(arguments.at(arguments.indexOf("--url") + 1), request.url);
        QVERIFY(arguments.contains("Authorization: Bearer abc"));
        QVERIFY(!arguments.join(' ').contains("top secret body"));
        QVERIFY(!arguments.contains("--insecure"));
        request.method = "HEAD";
        request.followRedirects = false;
        request.hasBody = false;
        request.headers = {{"X-Empty", ""}};
        const QStringList head = je::httpCurlArguments(request);
        QVERIFY(head.contains("--head"));
        QVERIFY(!head.contains("--request"));
        QVERIFY(!head.contains("--location"));
        QVERIFY(!head.contains("--data-binary"));
        QVERIFY(head.contains("X-Empty;"));
    }

    void displayedCommandsMaskCredentials() {
        const je::PreparedHttpRequest request = sampleRequest();
        const QString shown = je::httpDisplayCommand("curl", je::httpCurlArguments(request));
        QVERIFY(shown.contains("\"Authorization: ****\""));
        QVERIFY(shown.contains("\"Cookie: ****\""));
        QVERIFY(shown.contains("\"Accept: text/plain\""));
        QVERIFY2(!shown.contains("abc") && !shown.contains("secret") && !shown.contains("sid=1"), qPrintable(shown));
        QVERIFY(shown.contains("page=2"));
        const QList<je::HttpHeaderLine> masked = je::maskedHttpHeaders(request.headers);
        QCOMPARE(masked.at(0).value, QString("****"));
        QCOMPARE(masked.at(2).value, QString("text/plain"));
        QCOMPARE(je::maskedHttpUrl("https://example.com/a?b=1"), QString("https://example.com/a?b=1"));
    }

    void curlOutputKeepsTheFinalResponse() {
        const QByteArray output = "HTTP/1.1 100 Continue\r\n\r\n"
                                  "HTTP/1.1 301 Moved Permanently\r\nLocation: https://b/\r\nContent-Length: 0\r\n\r\n"
                                  "HTTP/2 200\r\ncontent-type: application/json\r\n\r\n{\"ok\":true}";
        const std::optional<je::HttpResponseData> response = je::parseCurlResponse(output);
        QVERIFY(response.has_value());
        QCOMPARE(response->status, 200);
        QCOMPARE(response->statusLine(), QString("HTTP/2 200"));
        QCOMPARE(je::httpHeaderValue(response->headers, "Content-Type"), QString("application/json"));
        QCOMPARE(response->body, QByteArray("{\"ok\":true}"));
        const auto redirect = je::parseCurlResponse("HTTP/1.1 302 Found\nLocation: /x\n\nmoved");
        QVERIFY(redirect.has_value());
        QCOMPARE(redirect->status, 302);
        QCOMPARE(redirect->body, QByteArray("moved"));
        QVERIFY(!je::parseCurlResponse("curl: (7) Failed to connect").has_value());
    }

    void bodiesAreClassified() {
        QCOMPARE(je::httpBodyKind("application/json; charset=utf-8", "{}"), je::HttpBodyKind::Json);
        QCOMPARE(je::httpBodyKind("application/problem+json", "{}"), je::HttpBodyKind::Json);
        QCOMPARE(je::httpBodyKind("text/html", "<p>"), je::HttpBodyKind::Html);
        QCOMPARE(je::httpBodyKind("image/png", QByteArray("\x89PNG", 4)), je::HttpBodyKind::Image);
        QCOMPARE(je::httpBodyKind("image/svg+xml", "<svg/>"), je::HttpBodyKind::Xml);
        QCOMPARE(je::httpBodyKind("", "[1]"), je::HttpBodyKind::Json);
        QCOMPARE(je::httpBodyKind("application/octet-stream", QByteArray("\0\1\2", 3)), je::HttpBodyKind::Binary);
        QCOMPARE(je::httpBodyExtension(je::HttpBodyKind::Image, "image/jpeg"), QString("jpg"));
        QCOMPARE(je::httpBodyExtension(je::HttpBodyKind::Xml, "image/svg+xml"), QString("svg"));
        QCOMPARE(je::httpDisplayBody(je::HttpBodyKind::Json, "{\"a\":[1,2]}"), QByteArray("{\n  \"a\": [\n    1,\n    2\n  ]\n}\n"));
        QCOMPARE(je::httpDisplayBody(je::HttpBodyKind::Json, "{broken"), QByteArray("{broken"));
    }

    void historyKeepsTheNewestEntriesMasked() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString directory = je::httpHistoryDirectory(root.path(), "C:/project");
        QVERIFY(directory.startsWith(root.path()));
        constexpr int kLimit = 3;
        constexpr int kWritten = 5;
        for (int i = 0; i < kWritten; ++i) {
            je::HttpHistoryEntry entry;
            entry.time = QDateTime::currentDateTime().addSecs(i);
            entry.title = QString("request %1").arg(i);
            entry.method = "GET";
            entry.url = "https://u:p@example.com/";
            entry.status = 200;
            entry.statusLine = "HTTP/1.1 200 OK";
            entry.requestHeaders = {{"Authorization", "Bearer abc"}};
            entry.responseHeaders = {{"Set-Cookie", "sid=1"}};
            entry.bodyFile = "json";
            QCOMPARE(je::appendHttpHistory(directory, &entry, "{\"i\": " + QByteArray::number(i) + "}", kLimit), QString());
            QVERIFY(entry.bodyFile.endsWith(".200.json"));
        }
        const QList<je::HttpHistoryEntry> entries = je::readHttpHistory(directory);
        QCOMPARE(entries.size(), kLimit);
        QCOMPARE(entries.first().title, QString("request 4"));
        QCOMPARE(entries.first().requestHeaders.first().value, QString("****"));
        QCOMPARE(entries.first().responseHeaders.first().value, QString("****"));
        QVERIFY(!entries.first().url.contains(":p@"));
        const QStringList bodies = QDir(directory).entryList({"*.json"}, QDir::Files);
        // 三個本文加上索引 / Three bodies plus the index.
        QCOMPARE(bodies.size(), kLimit + 1);
        const QString text = je::httpExchangeText(entries.first(), "{}");
        QVERIFY(text.startsWith("### request 4\nGET "));
        QVERIFY(text.contains("HTTP/1.1 200 OK\nSet-Cookie: ****\n\n{}"));
    }

    void handlersTakeValuesFromTheResponse_data() {
        QTest::addColumn<QString>("value");
        QTest::addColumn<QString>("expected");
        QTest::newRow("string") << "'it\\'s \\n'" << "it's \n";
        QTest::newRow("number") << "-12.5" << "-12.5";
        QTest::newRow("status") << "response.status" << "201";
        QTest::newRow("big integer") << "response.body.id" << "9007199254740993";
        QTest::newRow("fraction") << "response.body.ratio" << "1.5";
        QTest::newRow("boolean") << "response.body.ok" << "true";
        QTest::newRow("quoted key") << "response.body.user[\"first-name\"]" << "Ann";
        QTest::newRow("array item") << "response.body.items[1].id" << "x2";
        QTest::newRow("object") << "response.body.user" << R"({"first-name":"Ann"})";
        QTest::newRow("header, any case") << "response.headers.valueOf('x-token')" << "from-header";
        QTest::newRow("joined") << "\"Bearer \" + response.body.items[0].id + '/' + response.status" << "Bearer x1/201";
    }

    void handlersTakeValuesFromTheResponse() {
        QFETCH(QString, value);
        QFETCH(QString, expected);
        const auto result = je::runHttpHandler("client.global.set(\"v\", " + value + ")", sampleResponse());
        QCOMPARE(result.changes, (QList<je::HttpHandlerChange>{{je::HttpHandlerChange::Kind::Set, "v", expected}}));
    }

    void handlersRunCompletelyOrNotAtAll_data() {
        QTest::addColumn<QString>("script");
        QTest::newRow("condition") << "client.global.set('a', 1);\nif (response.status === 200) {\n  client.global.set('b', 2);\n}";
        QTest::newRow("variable") << "const t = response.body.text;\nclient.global.set('a', t);";
        QTest::newRow("method call") << "client.global.set('a', response.body.text.trim());";
        QTest::newRow("adding numbers") << "client.global.set('a', response.status + 1);";
        QTest::newRow("set inside a test") << "client.test('x', function() { client.global.set('a', 1); });";
        QTest::newRow("template") << "client.global.set('a', `${response.status}`);";
        QTest::newRow("optional chaining") << "client.global.set('a', response.body?.text);";
        QTest::newRow("escape") << "client.global.set('a', '\\x41');";
        QTest::newRow("exponent") << "client.global.set('a', 1e3);";
        QTest::newRow("open string") << "client.global.set('a', 'b);";
        QTest::newRow("open call") << "client.log('a'";
        QTest::newRow("open comment") << "client.global.set('a', /* 1);";
        QTest::newRow("no separator") << "client.global.set('a', 1) client.global.set('b', 1)";
        QTest::newRow("comma") << "client.global.set('a', 1), other()";
    }

    void handlersRunCompletelyOrNotAtAll() {
        QFETCH(QString, script);
        const auto result = je::runHttpHandler(script, sampleResponse());
        QVERIFY(result.changes.isEmpty());
        QCOMPARE(result.notes.size(), 1);
        QVERIFY2(result.notes.first().contains("not supported: "), qPrintable(result.notes.first()));
    }

    void handlerNotesNameVariablesAndNeverValues() {
        const auto result = je::runHttpHandler("// keep the token\n"
                                               "client.test(\"works (really)\", () => { client.assert(response.status === 201, \")\"); });\n"
                                               "client.global.set(\"token\", response.headers.valueOf(\"X-Token\"))\n"
                                               "client.global.set(\"none\", response.body.none)\n"
                                               "client.global.set(\"far\", response.body.items[9].id)\n"
                                               "client.global.clear(\"old\");",
                                               sampleResponse());
        QCOMPARE(result.changes.size(), 2);
        QCOMPARE(result.changes.last(), (je::HttpHandlerChange{je::HttpHandlerChange::Kind::Clear, "old", {}}));
        const QString notes = result.notes.join(u'\n');
        QVERIFY(notes.contains("token") && notes.contains("none, far") && notes.contains("client.test"));
        QVERIFY(!notes.contains("from-header"));
        QHash<QString, QString> values{{"old", "1"}, {"kept", "2"}};
        je::applyHttpHandlerChanges(result.changes, &values);
        QCOMPARE(values, (QHash<QString, QString>{{"kept", "2"}, {"token", "from-header"}}));
        je::applyHttpHandlerChanges(je::runHttpHandler("client.global.clearAll();", sampleResponse()).changes, &values);
        QVERIFY(values.isEmpty());
    }

    void laterRequestsUseWhatAHandlerSet() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = QDir(root.path()).filePath("login.http");
        QVERIFY(writeFile(path, "@token = from-file\n"
                                "### Log in\nPOST http://test.invalid/login\n\nuser=a\n\n"
                                "> {% client.global.set(\"token\", response.body.access.token);\n"
                                "client.global.set(\"next\", response.headers.valueOf(\"X-Next\")); %}\n\n"
                                "### Use it\nGET http://test.invalid/items/{{next}}\nAuthorization: Bearer {{token}}\n"));
        const QString log = QDir(root.path()).filePath("curl.log");
        qputenv(kFakeCurlLog, log.toUtf8());
        const auto restore = qScopeGuard([] { qunsetenv(kFakeCurlLog); });
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QWidget host;
        je::HttpClientPanel panel(&host);
        QString project = root.path();
        je::HttpClient::Hooks hooks;
        hooks.projectRoot = [&project] { return project; };
        hooks.currentEditor = [&editor] { return &editor; };
        hooks.showPanel = [&panel] { return &panel; };
        je::HttpClient client(hooks, &host);
        client.setCurlProgram(QCoreApplication::applicationFilePath());
        QSignalSpy finished(&client, &je::HttpClient::exchangeFinished);
        client.runAll(&editor);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, kExchangeTimeoutMs);
        QFile file(log);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QList<QByteArray> calls = file.readAll().trimmed().split('\n');
        QCOMPARE(calls.size(), 2);
        QVERIFY2(calls.last().contains("http://test.invalid/items/7"), calls.last().constData());
        QVERIFY2(calls.last().contains("Authorization: Bearer s3cret-value"), calls.last().constData());
        QCOMPARE(client.handlerVariables().size(), 2);
        QTRY_COMPARE_WITH_TIMEOUT(panel.entries().size(), 2, kExchangeTimeoutMs);
        for (const je::HttpHistoryEntry& entry : panel.entries()) {
            QVERIFY(!entry.notes.join(u'\n').contains("s3cret-value"));
        }
        // 換專案後不留下前一個專案的憑證 / Another project never sees the credentials of the previous one.
        QTemporaryDir other;
        project = other.path();
        client.runAt(&editor, 10);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 3, kExchangeTimeoutMs);
        QVERIFY(client.handlerVariables().isEmpty());
        file.seek(0);
        QVERIFY(file.readAll().trimmed().split('\n').last().contains("Bearer from-file"));
    }

    void damagedIndexCannotPointOutside() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QVERIFY(writeFile(QDir(root.path()).filePath("http-requests-log.json"),
                          R"([{"title": "x", "bodyFile": "../../secret.txt"}, {"title": "y", "bodyFile": "a.json"}])"));
        const QList<je::HttpHistoryEntry> entries = je::readHttpHistory(root.path());
        QCOMPARE(entries.size(), 2);
        QVERIFY(entries.at(0).bodyFile.isEmpty());
        QCOMPARE(entries.at(1).bodyFile, QString("a.json"));
    }

    void editorRunsTheRequestAtTheCaret() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = QDir(root.path()).filePath("api.http");
        // ftp:// 在送出前就被拒絕，不必連線 / ftp:// is refused before sending, so nothing connects.
        QVERIFY(writeFile(path, "# @name refused\nGET ftp://example.com/\n"));
        QVERIFY(writeFile(QDir(root.path()).filePath("http-client.env.json"), R"({"dev": {}, "test": {}})"));
        je::CodeEditor editor;
        QString error;
        QVERIFY(editor.loadFile(path, &error));
        QCOMPARE(editor.languageId(), QString("http"));
        QWidget host;
        je::HttpClientPanel* panel = nullptr;
        je::HttpClient::Hooks hooks;
        hooks.projectRoot = [&root] { return root.path(); };
        hooks.currentEditor = [&editor] { return &editor; };
        hooks.showPanel = [&panel, &host] {
            if (panel == nullptr) {
                panel = new je::HttpClientPanel(&host);
            }
            return panel;
        };
        je::HttpClient client(hooks, &host);
        client.setCurlProgram("curl-is-not-needed");
        QSignalSpy environments(&client, &je::HttpClient::environmentsLoaded);
        client.editorChanged();
        QVERIFY(environments.wait(kExchangeTimeoutMs));
        QCOMPARE(client.banner()->findChild<QComboBox*>("httpEnvironment")->count(), 3);
        QVERIFY(editor.runColumnWidth() > 0);
        QTextCursor cursor(editor.document()->findBlockByNumber(1));
        editor.setTextCursor(cursor);
        QSignalSpy finished(&client, &je::HttpClient::exchangeFinished);
        QTest::keyClick(&editor, Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(finished.wait(kExchangeTimeoutMs));
        QCOMPARE(editor.document()->blockCount(), 3);  // Ctrl+Enter 沒有拆行 / Ctrl+Enter did not split the line.
        QVERIFY(panel != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(!panel->entries().isEmpty(), kExchangeTimeoutMs);
        QCOMPARE(panel->entries().first().title, QString("refused"));
        QVERIFY(!panel->entries().first().error.isEmpty());
        QVERIFY(!client.isRunning());
    }

    void curlAcceptsTheArguments() {
        const QString curl = systemCurl();
        if (curl.isEmpty()) {
            QSKIP("curl is not installed");
        }
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = QDir(root.path()).filePath("local.http");
        // 只連本機一個沒人聽的埠：不上網，但 curl 要接受每個參數才會走到連線那一步
        // Only a closed port on this machine: no network, yet curl must accept every argument to reach the connect step.
        QVERIFY(writeFile(path, "POST http://127.0.0.1:9/\nAuthorization: Bearer abc\n\nbody\n"));
        je::CodeEditor editor;
        QString error;
        QVERIFY(editor.loadFile(path, &error));
        QWidget host;
        je::HttpClientPanel* panel = nullptr;
        je::HttpClient::Hooks hooks;
        hooks.projectRoot = [&root] { return root.path(); };
        hooks.currentEditor = [&editor] { return &editor; };
        hooks.showPanel = [&panel, &host] {
            if (panel == nullptr) {
                panel = new je::HttpClientPanel(&host);
            }
            return panel;
        };
        je::HttpClient client(hooks, &host);
        client.setCurlProgram(curl);
        QSignalSpy finished(&client, &je::HttpClient::exchangeFinished);
        client.runAll(&editor);
        QVERIFY(finished.wait(kExchangeTimeoutMs));
        QTRY_VERIFY_WITH_TIMEOUT(panel != nullptr && !panel->entries().isEmpty(), kExchangeTimeoutMs);
        const je::HttpHistoryEntry entry = panel->entries().first();
        QVERIFY2(!entry.error.isEmpty(), "a closed port must fail");
        QVERIFY2(!entry.error.contains("option", Qt::CaseInsensitive), qPrintable(entry.error));
        QVERIFY(!entry.notes.isEmpty() && entry.notes.first().contains("Authorization: ****"));
    }
};

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsSet(kFakeCurlLog)) {
        const QCoreApplication app(argc, argv);
        return runAsCurl(QCoreApplication::arguments().mid(1));
    }
    QApplication app(argc, argv);
    TestHttpRequests test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_http_requests.moc"
