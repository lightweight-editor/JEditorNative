#include "core/LspTypes.h"
#include "core/McpDiskRename.h"
#include "core/McpFiles.h"
#include "core/McpProtocol.h"
#include "core/ProcessTree.h"
#include "core/ReviewCommentFile.h"
#include "core/RunConfig.h"
#include "core/Settings.h"
#include "core/WorktreeOverview.h"

#include "GitFixture.h"
#include "McpHttp.h"
#include "McpStdio.h"

#include <QStandardPaths>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUuid>

using mcp_fixture::Client;
using mcp_fixture::request;
using mcp_fixture::writeFile;

namespace {

constexpr int kWaitSeconds = 45;
constexpr int kExitMs = 10000;

QStringList tools(Client& client) {
    QStringList names;
    const auto listed = client.ask("tools/list").value("result").toObject().value("tools").toArray();
    for (const auto& tool : listed) {
        names.append(tool.toObject().value("name").toString());
    }
    return names;
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

}  // namespace

class TestMcpHeadless : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        python_ = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        je::openSettings()->setValue(je::settings_keys::kInterpreter, python_);
    }

    void noWindowOrRelay() {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath() + "/範例 project";
        writeFile(dir.filePath(".git/marker"), "");
        writeFile(dir.filePath("outside.txt"), "outside");
        writeFile(root + "/main.py", "# hello\nprint(42)\n");
        writeFile(root + "/.venv/ignored.py", "print(99)");
        const QDir instances(je::configDirectory() + "/instances");
        const auto before = instances.entryList();
        Client client(dir.path(), {"--headless", "--stdio", "--project", root});
        const auto init = client.ask("initialize", {{"protocolVersion", "2025-06-18"}}).value("result").toObject();
        QCOMPARE(init.value("protocolVersion").toString(), QString("2025-06-18"));
        QVERIFY(init.value("instructions").toString().contains("headless"));
        QCOMPARE(tools(client).size(), je::mcpTools(je::McpAccess::Read).size());
        QVERIFY(client.call("get_open_files").contains("No files"));
        QCOMPARE(client.call("list_files"), QString("main.py"));
        QCOMPARE(client.call("search_text", {{"query", "PRINT"}}), QString("main.py:2: print(42)"));
        QCOMPARE(client.call("read_file", {{"path", "main.py"}}), QString("# hello\nprint(42)\n"));
        client.call("read_file", {{"path", "../outside.txt"}});
        QVERIFY(client.failed);
        client.call("open_file", {{"path", "main.py"}, {"line", 2}});
        QCOMPARE(client.call("get_open_files"), "* " + root + "/main.py");
        const auto state = QJsonDocument::fromJson(client.call("get_current_editor").toUtf8()).object();
        QCOMPARE(state.value("line").toInt(), 2);
        QCOMPARE(state.value("path").toString(), root + "/main.py");
        writeFile(root + "/added.py", "later");
        QCOMPARE(client.call("list_files", {{"filter", "added"}}), QString("added.py"));
        Client independent(root, {"--headless"});
        QVERIFY(independent.call("get_open_files").contains("No files"));
        QCOMPARE(QDir(instances.path()).entryList(), before);
    }

    void projectRootsKeepTheirSystemAlias() {
#ifdef Q_OS_MACOS
        QTemporaryDir dir("/tmp/jeditor-mcp-files-XXXXXX");
#else
        QTemporaryDir dir;
#endif
        QVERIFY(dir.isValid());
        const auto disk = QFileInfo(dir.path()).canonicalFilePath();
        const auto display = je::withoutSystemAlias(disk);
#ifdef Q_OS_MACOS
        QVERIFY(display != disk);
#endif
        const QString path = "source.py";
        writeFile(disk + '/' + path, "print(42)\n");
        for (const auto& root : {display, disk}) {
            const auto file = root + '/' + path;
            QCOMPARE(je::mcpDiskPath(root, path), QFileInfo(file).canonicalFilePath());
            QCOMPARE(je::readMcpFile(root, file).text, QString("print(42)\n"));
            QCOMPARE(je::readMcpFile(root, path, {{je::pathKey(file), "editing"}}).text, QString("editing"));
            QCOMPARE(je::searchMcpFiles(root, {path}, {}, {{"query", "print"}}).text, QString("source.py:1: print(42)"));
            QVERIFY(je::mcpDiskPath(root, "../other.py").isEmpty());
        }
    }

    void linksStayOutsideTheSession() {
        QTemporaryDir dir;
        const auto project = dir.filePath("project");
        const auto outside = dir.filePath("outside");
        const auto link = project + "/linked";
        writeFile(outside + "/script.py", "print('outside')\n");
        QVERIFY(QDir().mkpath(project));
#ifdef Q_OS_WIN
        if (!QFileInfo(python_).isExecutable()) {
            QSKIP("Set JEDITOR_TEST_PYTHON to create a Windows junction");
        }
        // 建立 junction 不需要建立符號連結的權限 / A junction works even without the privilege to create symlinks.
        QCOMPARE(QProcess::execute(python_, {"-I", "-c", "import sys, _winapi; _winapi.CreateJunction(*sys.argv[1:])",
                                             QDir::toNativeSeparators(outside), QDir::toNativeSeparators(link)}), 0);
#else
        QVERIFY(QFile::link(outside, link));
#endif
        const QString path = "linked/script.py";
        Client client(project, {"--headless", "--access", "run"});
        QVERIFY(!client.call("list_files").contains("script.py"));
        QCOMPARE(client.call("search_text", {{"query", "outside"}}), QString("No matches."));
        for (const auto* tool : {"read_file", "open_file", "get_symbols"}) {
            client.call(tool, {{"path", path}});
            QVERIFY2(client.failed, tool);
        }
        client.call("run_tests", {{"target", path}});
        QVERIFY(client.failed);
        client.call("start_debugging", {{"target", path}});
        QVERIFY(client.failed);
    }

    void accessAndArguments() {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        Client client(root, {"--headless"});
        client.call("run_tests");
        QVERIFY(client.failed);
        client.call("rename_symbol", {{"path", "a.py"}, {"line", 1}, {"symbol", "a"}, {"new_name", "b"}});
        QVERIFY(client.failed);
        for (const auto& args : QList<QJsonObject>{{{"limit", 0}}, {{"limit", 1.5}}, {{"filter", false}}, {{"access", "change"}}}) {
            const auto response = client.ask("tools/call", {{"name", "list_files"}, {"arguments", args}});
            QCOMPARE(response.value("error").toObject().value("code").toInt(), -32602);
        }
        Client allowed(root, {"--headless", "--access", "change"});
        QCOMPARE(tools(allowed).size(), je::mcpTools(je::McpAccess::Change).size());
        je::openSettings()->setValue(je::projectKey(root, "mcpAccess"), "off");
        QCOMPARE(tools(allowed).size(), 0);
        allowed.call("list_files");
        QVERIFY(allowed.failed);
    }

    void eofDrainsRequests() {
        QTemporaryDir dir;
        writeFile(dir.filePath("empty"), "");
        QProcess process;
        process.start(JEDITOR_MCP_HELPER, {"--headless", "--project", dir.path()});
        QVERIFY(process.waitForStarted());
        process.write("bad json\n{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n");
        const QJsonObject params{{"name", "read_file"}, {"arguments", QJsonObject{{"path", "empty"}}}};
        process.write(QJsonDocument(request("tools/call", 2, params)).toJson(QJsonDocument::Compact) + '\n');
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(kExitMs));
        QCOMPARE(process.exitCode(), 0);
        QCOMPARE(QJsonDocument::fromJson(process.readLine()).object().value("error").toObject().value("code").toInt(), -32700);
        const auto answer = QJsonDocument::fromJson(process.readLine()).object();
        QCOMPARE(answer.value("id").toInt(), 2);
        QCOMPARE(answer.value("result").toObject().value("isError"), QJsonValue(false));
        QVERIFY(process.readAllStandardOutput().isEmpty());
    }

    void rejectsInvalidStartup() {
        QTemporaryDir dir;
        const QList<QStringList> invalid{{"--start-editor"}, {"--access", "full"}, {"--project", dir.filePath("missing")},
                                         {"--project"}, {"--headless"}, {"--access", "read", "--access", "change"}, {"--http", "0"}};
        for (const auto& options : invalid) {
            QProcess process;
            auto env = QProcessEnvironment::systemEnvironment();
            env.remove("JEDITOR_MCP_TOKEN");
            process.setProcessEnvironment(env);
            process.start(JEDITOR_MCP_HELPER, QStringList{"--headless"} + options);
            process.closeWriteChannel();
            QVERIFY(process.waitForFinished(kExitMs));
            QCOMPARE(process.exitCode(), 2);
            QVERIFY(process.readAllStandardOutput().isEmpty());
            QVERIFY(!process.readAllStandardError().isEmpty());
        }
    }

    void httpSharesOnlyThisSession() {
        using namespace mcp_fixture;
        QTemporaryDir dir;
        writeFile(dir.filePath("example.txt"), "Hello");
        QProcess process;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("JEDITOR_MCP_TOKEN", QString::fromLatin1(kToken));
        process.setProcessEnvironment(env);
        process.setReadChannel(QProcess::StandardError);
        process.start(JEDITOR_MCP_HELPER, {"--headless", "--project", dir.path(), "--http", "0"});
        QVERIFY(process.waitForReadyRead(kExitMs));
        const auto address = process.readLine().trimmed();
        QVERIFY(!address.contains(kToken));
        const int port = QUrl(QString::fromUtf8(address)).port();
        QVERIFY2(port > 0, address.constData());
        const auto local = static_cast<quint16>(port);
        QVERIFY(exchange(local, post(request("ping"), "bad")).startsWith("HTTP/1.1 401"));
        QVERIFY(exchange(local, post(request("ping"), kToken, "Origin: https://example.org\r\n")).startsWith("HTTP/1.1 403"));
        QVERIFY(exchange(local, post({{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}})).startsWith("HTTP/1.1 202"));
        const auto open = request("tools/call", 7, {{"name", "open_file"}, {"arguments", QJsonObject{{"path", "example.txt"}}}});
        QCOMPARE(jsonBody(exchange(local, post(open))).value("result").toObject().value("isError"), QJsonValue(false));
        process.setReadChannel(QProcess::StandardOutput);
        process.write(QJsonDocument(request("tools/call", 9, {{"name", "get_open_files"}})).toJson(QJsonDocument::Compact) + '\n');
        QVERIFY(process.waitForReadyRead(kExitMs));
        QVERIFY(process.readLine().contains("example.txt"));
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(kExitMs));
        QCOMPARE(process.exitCode(), 0);
    }

    void subprojectDoesNotInheritParentReviews() {
        TestRepo repo;
        repo.init();
        const QString root = repo.dir.path();
        writeFile(repo.dir.filePath("sub/file.txt"), "inside");
        QString error;
        const auto store = je::openCheckpointStore(je::checkpointContext(root), je::configDirectory() + "/checkpoints", &error);
        QVERIFY2(store.isValid(), qPrintable(error));
        je::ReviewCommentFile file;
        file.load(store);
        je::ReviewComment item{.id = 1, .path = "example.txt", .line = 1, .text = "Parent note"};
        QCOMPARE(file.save(store, {item}, 1).error, je::ReviewCommentFile::Error::None);
        Client child(root, {"--headless", "--project", "sub"});
        const auto result = child.call("get_review_comments");
        QVERIFY2(!child.failed && result.contains("no open review comments"), qPrintable(result));
        child.call("resolve_review_comment", {{"id", 1}, {"note", "test"}});
        QVERIFY(child.failed);
        QVERIFY(!file.load(store).comments.first().handled);
    }

    void reviewAndProgress() {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        writeFile(root + "/code.py", "# added\nx = 42\n");
        QString error;
        const auto store = je::openCheckpointStore(je::checkpointContext(root), je::configDirectory() + "/checkpoints", &error);
        QVERIFY2(store.isValid(), qPrintable(error));
        je::ReviewCommentFile file;
        file.load(store);
        je::ReviewComment item{.id = 1, .path = "code.py", .line = 1, .code = "x = 42", .text = "Why?"};
        item.replyRevision = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QCOMPARE(file.save(store, {item}, 7).error, je::ReviewCommentFile::Error::None);
        Client client(root, {"--headless"});
        const auto comments = QJsonDocument::fromJson(client.call("get_review_comments").toUtf8()).array();
        QCOMPARE(comments.size(), 1);
        QCOMPARE(comments.first().toObject().value("line").toInt(), 2);
        QCOMPARE(comments.first().toObject().value("reply_revision").toString(), item.replyRevision);
        QJsonObject args{{"id", 1}, {"note", "Explained"}};
        client.call("resolve_review_comment", args);
        QVERIFY(client.failed);
        args.insert("reply_revision", item.replyRevision);
        QVERIFY(client.call("resolve_review_comment", args).contains("left: 0"));
        client.call("resolve_review_comment", args);
        QVERIFY(!client.failed);
        args.insert("note", "Different");
        client.call("resolve_review_comment", args);
        QVERIFY(client.failed);
        const auto saved = file.load(store);
        QCOMPARE(saved.lastId, 7);
        QCOMPARE(saved.comments.first().note, QString("Explained"));
        client.call("report_progress", {{"note", "Ready\nnow"}, {"ready_for_review", true}});
        const auto progress = je::readProgressNote(store);
        QVERIFY(progress && progress->ready);
        QCOMPARE(progress->text, QString("Ready now"));
    }

    void staleRenamesAndRollback() {
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        const auto resolve = [root](const QString& path) { return je::mcpDiskPath(root, path); };
        const QString first = root + "/a.py";
        const QString second = root + "/b.py";
        const je::LspTextEdit edit{{{0, 0}, {0, 3}}, "new"};
        const je::McpCodeTools::Rename change{{{first, {edit}}, {second, {edit}}}, {first, "old = 1\n", 1}, "old"};
        writeFile(first, "old = 1\n");
        writeFile(second, "other = 2\n");
        const auto stale = je::applyMcpDiskRename(change, resolve, [] { return true; });
        QVERIFY(stale.value("isError").toBool());
        QCOMPARE(read(first), QByteArray("old = 1\n"));
        writeFile(second, "old = 2\n");
        bool interrupted = false;
        const auto result = je::applyMcpDiskRename(change, resolve, [&] {
            if (read(first) == "new = 1\n") {
                interrupted = true;
                writeFile(second, "external update\n");
            }
            return true;
        });
        QVERIFY(interrupted);
        QVERIFY(result.value("isError").toBool());
        QCOMPARE(read(first), QByteArray("old = 1\n"));
        QCOMPARE(read(second), QByteArray("external update\n"));
    }

    void eofStopsChildProcesses_data() {
        QTest::addColumn<bool>("debug");
        QTest::newRow("pytest") << false;
        QTest::newRow("debugpy") << true;
    }

    void eofStopsChildProcesses() {
        QFETCH(bool, debug);
        if (!hasRunners()) {
            QSKIP("pytest and debugpy are not installed");
        }
        QTemporaryDir dir;
        writeFile(dir.filePath("test_sleep.py"), "import os, pathlib, time\n\ndef test_sleep():\n"
                  "    pathlib.Path('test.pid').write_text(str(os.getpid()))\n    time.sleep(120)\n\n"
                  "if __name__ == '__main__':\n    test_sleep()\n");
        qint64 pid = 0;
        {
            Client client(dir.path(), {"--headless", "--access", "run"});
            if (debug) {
                client.call("start_debugging", {{"target", "test_sleep.py"}, {"wait_seconds", 0}});
                QVERIFY(!client.failed);
            } else {
                QVERIFY(client.call("run_tests", {{"target", "test_sleep.py"}}).contains("Started run"));
            }
            QTRY_VERIFY_WITH_TIMEOUT((pid = read(dir.filePath("test.pid")).toLongLong()) > 0, kExitMs);
            QVERIFY(je::processRuns(pid));
        }
        QTRY_VERIFY_WITH_TIMEOUT(!je::processRuns(pid), kExitMs);
    }

    void codeIntelligenceAndRename_data() {
        QTest::addColumn<QString>("command");
        if (const auto ty = qEnvironmentVariable("JEDITOR_TEST_TY"); !ty.isEmpty()) {
            QTest::newRow("ty") << u'"' + ty + "\" server";
        }
        const auto pyright = QStandardPaths::findExecutable("basedpyright-langserver");
        QTest::newRow("basedpyright") << (pyright.isEmpty() ? QString() : u'"' + pyright + "\" --stdio");
    }

    void codeIntelligenceAndRename() {
        QFETCH(QString, command);
        if (command.isEmpty()) {
            QSKIP("Language server unavailable");
        }
        je::openSettings()->setValue("lsp/python", command);
        QTemporaryDir dir;
        writeFile(dir.filePath("pyproject.toml"), "[project]\nname = 'sample'\nversion = '1'\n");
        writeFile(dir.filePath("helpers.py"), "def helper(n: int) -> int:\r\n    return n\r\n");
        const QByteArray use = "from helpers import helper\n\nprint(helper(1))\n";
        writeFile(dir.filePath("use.py"), use);
        Client client(dir.path(), {"--headless", "--access", "change"});
        const QJsonObject call{{"path", "use.py"}, {"line", 3}, {"symbol", "helper"}};
        const auto symbols = client.call("get_symbols", {{"path", "helpers.py"}});
        QVERIFY2(symbols.contains("helper (line 1)"), qPrintable(symbols));
        QVERIFY(client.call("go_to_definition", call).contains("helpers.py:1:5: def helper"));
        QString references;
        QTRY_VERIFY2((references = client.call("find_references", call)).contains("use.py:3:7") && references.contains("helpers.py:1:5"),
                     qPrintable(references));
        auto rename = call;
        rename.insert("new_name", "helped");
        const auto preview = client.call("preview_rename", rename);
        QVERIFY2(preview.contains("2 files would change"), qPrintable(preview));
        QCOMPARE(read(dir.filePath("use.py")), use);
        const auto result = client.call("rename_symbol", rename);
        QVERIFY2(!client.failed && result.contains("Changed 2 files"), qPrintable(result));
        QCOMPARE(read(dir.filePath("helpers.py")), QByteArray("def helped(n: int) -> int:\r\n    return n\r\n"));
        QCOMPARE(read(dir.filePath("use.py")), QByteArray("from helpers import helped\n\nprint(helped(1))\n"));
        writeFile(dir.filePath("use.py"), "def f() -> int:\n    return 'bad'\n");
        const auto problems = client.call("get_problems", {{"path", "use.py"}});
        QVERIFY2(problems.contains("use.py:2:"), qPrintable(problems));
        const auto changed = client.call("get_problems", {{"changed_since", "last_commit"}});
        QVERIFY2(changed.contains("use.py:2:"), qPrintable(changed));
    }

    void cancelWhileStartingTheServer() {
        const auto pyright = QStandardPaths::findExecutable("basedpyright-langserver");
        if (pyright.isEmpty()) {
            QSKIP("basedpyright is not installed");
        }
        je::openSettings()->setValue("lsp/python", u'"' + pyright + "\" --stdio");
        QTemporaryDir dir;
        const QByteArray contents = "def before():\n    pass\n";
        writeFile(dir.filePath("main.py"), contents);
        QProcess process;
        process.start(JEDITOR_MCP_HELPER, {"--headless", "--project", dir.path(), "--access", "change"});
        QVERIFY(process.waitForStarted());
        const auto send = [&](const QJsonObject& message) { process.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n'); };
        const QJsonObject args{{"path", "main.py"}, {"line", 1}, {"symbol", "before"}, {"new_name", "after"}};
        send(request("tools/call", 42, {{"name", "rename_symbol"}, {"arguments", args}}));
        send({{"jsonrpc", "2.0"}, {"method", "notifications/cancelled"}, {"params", QJsonObject{{"requestId", 42}}}});
        send({{"jsonrpc", "2.0"}, {"method", "ping"}, {"id", "alive"}});
        send(request("tools/call", 43, {{"name", "get_symbols"}, {"arguments", QJsonObject{{"path", "main.py"}}}}));
        QVERIFY(process.waitForReadyRead(kExitMs));
        QCOMPARE(QJsonDocument::fromJson(process.readLine()).object().value("id").toString(), QString("alive"));
        if (!process.canReadLine()) {
            QVERIFY(process.waitForReadyRead(kExitMs));
        }
        QCOMPARE(QJsonDocument::fromJson(process.readLine()).object().value("id").toInt(), 43);
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(kExitMs));
        QCOMPARE(process.exitCode(), 0);
        QVERIFY(process.readAllStandardOutput().isEmpty());
        QCOMPARE(read(dir.filePath("main.py")), contents);
    }

    void fileLimitsAndRecovery() {
        QTemporaryDir dir;
        constexpr int kMiB = 1024 * 1024;
        writeFile(dir.filePath("too-large"), QByteArray(kMiB + 1, 'a'));
        writeFile(dir.filePath("binary"), QByteArray("binary\0", 7));
        Client client(dir.path(), {"--headless"});
        for (const auto& name : {"too-large", "binary", "missing", "."}) {
            client.call("read_file", {{"path", name}});
            QVERIFY(client.failed);
        }
        QProcess process;
        process.start(JEDITOR_MCP_HELPER, {"--headless", "--project", dir.path()});
        QVERIFY(process.waitForStarted());
        process.write(QByteArray(kMiB + 1, 'x') + '\n');
        process.write(QJsonDocument(request("ping", 7)).toJson(QJsonDocument::Compact));
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(kExitMs));
        QCOMPARE(process.exitCode(), 0);
        QCOMPARE(QJsonDocument::fromJson(process.readLine()).object().value("error").toObject().value("code").toInt(), -32600);
        QCOMPARE(QJsonDocument::fromJson(process.readLine()).object().value("id").toInt(), 7);
    }

    void testsAndSavedConfigurations() {
        if (!hasRunners()) {
            QSKIP("pytest and debugpy are not installed");
        }
        QTemporaryDir dir;
        const QString root = QFileInfo(dir.path()).canonicalFilePath();
        writeFile(dir.filePath("test_example.py"), "import time\n\ndef test_bad():\n    assert 1 == 2\n\ndef test_slow():\n    time.sleep(60)\n");
        const je::RunConfig config{.name = "One case", .kind = je::RunConfig::Kind::Pytest, .target = "test_example.py::test_bad"};
        const je::RunConfig outside{.name = "Outside", .kind = je::RunConfig::Kind::Pytest, .target = ".."};
        je::openSettings()->setValue(je::projectKey(root, "runConfigs"), QJsonDocument(je::runConfigsToJson({config, outside})).toJson());
        Client client(root, {"--headless", "--access", "run"});
        QVERIFY(!tools(client).contains("rename_symbol"));
        client.call("run_tests", {{"target", "../other.py"}});
        QVERIFY(client.failed);
        client.call("run_tests", {{"configuration", "Outside"}});
        QVERIFY(client.failed);
        const QJsonObject mixed{{"configuration", "One case"}, {"target", "test_example.py"}};
        const auto response = client.ask("tools/call", {{"name", "run_tests"}, {"arguments", mixed}});
        QCOMPARE(response.value("error").toObject().value("code").toInt(), -32602);
        const auto start = client.call("run_tests", {{"configuration", "One case"}});
        QVERIFY2(start.contains("Started run 1"), qPrintable(start));
        const auto result = client.call("get_test_results", {{"run_id", 1}, {"wait_seconds", kWaitSeconds}});
        QVERIFY2(result.contains("1 failed") && result.contains("test_bad") && result.contains("assert 1 == 2"), qPrintable(result));
        QVERIFY(client.call("run_tests", {{"target", "test_example.py::test_slow"}}).contains("Started run 2"));
        QVERIFY(client.call("get_test_results", {{"wait_seconds", 1}}).contains("still"));
        client.call("stop_tests", {{"run_id", 2}});
        const auto stopped = client.call("get_test_results", {{"wait_seconds", kWaitSeconds}});
        QVERIFY2(stopped.contains("Stopped"), qPrintable(stopped));
        QVERIFY(client.call("get_test_results", {{"run_id", 1}}).contains("1 failed"));
    }

    void stopBeforeLaunchDoesNotStartTheTests() {
        if (!hasRunners()) {
            QSKIP("pytest and debugpy are not installed");
        }
        QTemporaryDir dir;
        const auto root = QFileInfo(dir.path()).canonicalFilePath();
        writeFile(dir.filePath("prepare.py"), "import os, pathlib, time\n"
                  "assert 'JEDITOR_MCP_TOKEN' not in os.environ\n"
                  "pathlib.Path('prepare.pid').write_text(str(os.getpid()))\ntime.sleep(120)\n");
        writeFile(dir.filePath("test_never.py"), "import pathlib\npathlib.Path('started').touch()\n");
        je::RunConfig config{.name = "With setup", .kind = je::RunConfig::Kind::Pytest, .target = "test_never.py"};
        config.beforeLaunch.append({.program = python_, .arguments = "prepare.py"});
        je::openSettings()->setValue(je::projectKey(root, "runConfigs"), QJsonDocument(je::runConfigsToJson({config})).toJson());
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("JEDITOR_MCP_TOKEN", QString::fromLatin1(mcp_fixture::kToken));
        Client client(root, {"--headless", "--access", "run", "--http", "0"}, env);
        QVERIFY(client.call("run_tests", {{"configuration", config.name}}).contains("Started run 1"));
        qint64 pid = 0;
        QTRY_VERIFY_WITH_TIMEOUT((pid = read(dir.filePath("prepare.pid")).toLongLong()) > 0, kExitMs);
        QVERIFY(client.call("get_test_results").contains("being prepared"));
        client.call("stop_tests", {{"run_id", 1}});
        QTRY_VERIFY_WITH_TIMEOUT(!je::processRuns(pid), kExitMs);
        QVERIFY(client.call("get_test_results").contains("Stopped"));
        QVERIFY(!QFileInfo::exists(dir.filePath("started")));
    }

    void debugSession() {
        if (!hasRunners()) {
            QSKIP("pytest and debugpy are not installed");
        }
        QTemporaryDir dir;
        writeFile(dir.filePath("app.py"), "def main():\n    x = 41\n    x += 1\n    print(x)\n\nmain()\n");
        Client client(dir.path(), {"--headless", "--access", "run"});
        const QJsonObject point{{"path", "app.py"}, {"line", 3}};
        client.call("set_breakpoint", point);
        QVERIFY(client.call("list_breakpoints").contains("app.py:3"));
        const auto stop = client.call("start_debugging", {{"target", "app.py"}, {"wait_seconds", kWaitSeconds}});
        QVERIFY2(stop.contains("breakpoint") && stop.contains("app.py:3"), qPrintable(stop));
        QCOMPARE(client.call("evaluate", {{"expression", "x + 1"}}), QString("42"));
        const auto step = client.call("debug_control", {{"action", "step_over"}, {"wait_seconds", kWaitSeconds}});
        QVERIFY2(step.contains("app.py:4"), qPrintable(step));
        QVERIFY(client.call("get_debug_state").contains("x = 42"));
        QVERIFY(client.call("remove_breakpoint", point).contains("no breakpoints"));
        const auto end = client.call("debug_control", {{"action", "continue"}, {"wait_seconds", kWaitSeconds}});
        QVERIFY2(end.contains("has ended"), qPrintable(end));
    }

private:
    bool hasRunners() const {
        QProcess probe;
        probe.start(python_, {"-c", "import debugpy, pytest"});
        return probe.waitForFinished() && probe.exitCode() == 0;
    }

    QString python_;
};

QTEST_GUILESS_MAIN(TestMcpHeadless)
#include "test_mcp_headless.moc"
