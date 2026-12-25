// 遠端專案的執行、測試與覆蓋率：路徑對應、送出的內容，以及從視窗操作的整條流程。
// Runs, tests and coverage of a remote project: the path mapping, what is sent, and the whole flow from the window.

#include "core/ConsoleProcess.h"
#include "core/BreakpointStore.h"
#include "core/Coverage.h"
#include "core/Deployment.h"
#include "core/PytestResults.h"
#include "core/RemoteRun.h"
#include "core/Settings.h"
#include "McpClient.h"
#include "RemoteCliFixture.h"
#include "ui/CodeEditor.h"
#include "ui/ConsoleOutput.h"
#include "ui/CoveragePanel.h"
#include "ui/DebugSession.h"
#include "ui/DeploymentQueue.h"
#include "ui/MainWindow.h"
#include "ui/RunPanel.h"
#include "ui/SharedDebug.h"
#include "ui/TestsPanel.h"

#include <QAction>
#include <QComboBox>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStatusBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

#include <atomic>

namespace {

using Action = je::RemoteRequest::Action;

bool writeFile(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

QByteArray bytesOf(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QAction* actionNamed(je::MainWindow& window, const QString& title) {
    for (auto* action : window.findChildren<QAction*>()) {
        // 「Run」也是選單標題與工具列的名稱，所以看提示文字 / "Run" is also a menu's and a toolbar's name, so go by the tool tip.
        if (action->toolTip() == title && action->isEnabled()) {
            return action;
        }
    }
    return nullptr;
}

QString outputOf(je::MainWindow& window) {
    QString text;
    for (auto* output : window.findChildren<je::ConsoleOutput*>()) {
        text += output->toPlainText();
    }
    return text;
}

je::RemoteHost hostFor(const QString& project) {
    je::RemoteHost host;
    host.name = "Remote";
    host.address = "dev@host.example";
    host.project = project;
    host.root = "/srv/app";
    return host;
}

}  // namespace

class TestRemoteRun : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(settings_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", settings_.path().toUtf8());
        directory_ = QDir::currentPath();
    }

    void init() { qunsetenv("JEDITOR_REMOTE_MODE"); }

    void cleanup() { QDir::setCurrent(directory_); }

    void localPathsBecomeRemoteOnesOnlyInsideTheProject() {
        QTemporaryDir project;
        QTemporaryDir reports;
        QVERIFY(writeFile(reports.filePath("results.xml.targets"), "a"));
        je::RunCommand command;
        command.remote = hostFor(QDir::cleanPath(project.path()));
        const QString& root = command.remote->project;
        command.program = "python3";
        command.workingDirectory = root + "/src";
        command.arguments = {root + "/tests/test_a.py::test_b[c\\d]", QDir::toNativeSeparators(root + "/main.py"), root + "-other/x.py",
                             "--junitxml=" + reports.filePath("results.xml"), "--out=" + QDir::toNativeSeparators(root),
                             "print('" + root + "')", "plain\\text"};
        command.environment.insert("PYTHONPATH", QStringList({QDir::toNativeSeparators(root), root + "/src"}).join(QDir::listSeparator()));
        command.environment.insert("DATA", root + "/data");
        const auto request = je::remoteRunRequest(command, reports.path());
        const auto& program = request.program;
        const QString scratch = "/tmp/jeditor-" + program.token;
        QCOMPARE(request.action, Action::Exec);
        QCOMPARE(program.token.size(), 32);
        QCOMPARE(program.program, QString());
        QCOMPARE(program.workingDirectory, QString("/srv/app/src"));
        QCOMPARE(program.arguments, QStringList({"/srv/app/tests/test_a.py::test_b[c\\d]", "/srv/app/main.py", root + "-other/x.py",
                                                 "--junitxml=" + scratch + "/results.xml", "--out=/srv/app", "print('" + root + "')",
                                                 "plain\\text"}));
        QCOMPARE(program.environment.value("PYTHONPATH"), QString("/srv/app:/srv/app/src"));
        QCOMPARE(program.environment.value("DATA"), QString("/srv/app/data"));
        QCOMPARE(program.environment.value("PYTHONUNBUFFERED"), QString("1"));
        // 這台電腦的環境變數不會送出去 / This computer's own environment is never sent.
        QVERIFY(!program.environment.contains("PATH"));
        QCOMPARE(program.files.size(), 1);
        QCOMPARE(je::remoteCollectRequest(request).program.files, QStringList{"results.xml.targets"});
        QCOMPARE(je::localOutputPath(command, "/srv/app/pkg/a.py"), root + "/pkg/a.py");
        QCOMPARE(je::localOutputPath(command, "/srv/app"), root);
        QCOMPARE(je::localOutputPath(command, "/srv/application/a.py"), QString("/srv/application/a.py"));
        QCOMPARE(je::localOutputPath(command, "/usr/lib/python3/os.py"), QString("/usr/lib/python3/os.py"));
        QVERIFY(je::remoteDisplayText(command, reports.path()).contains("--junitxml=/tmp/jeditor-…/results.xml"));
    }

    void environmentTravelsOverStdinAndOnlyServersForwardAPort() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        QTemporaryDir project;
        je::RunCommand command;
        command.remote = hostFor(QDir::cleanPath(QFileInfo(project.path()).canonicalFilePath()));
        command.program = "python3";
        command.workingDirectory = command.remote->project;
        command.arguments = {"-m", "app"};
        command.environment.insert("TOKEN", "sentinel-secret");
        auto result = je::startRemoteRequest(je::remoteRunRequest(command, {})).result();
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        const auto all = result.command.arguments.join(u' ');
        QVERIFY(!all.contains("sentinel-secret"));
        QVERIFY(!QByteArray::fromBase64(result.command.arguments.last().toLatin1()).contains("sentinel-secret"));
        QVERIFY(result.command.input.contains("sentinel-secret"));
        QVERIFY(all.contains("ClearAllForwardings=yes"));
        QVERIFY(!result.command.arguments.contains("-L"));
        command.forwardedPort = 8000;
        result = je::startRemoteRequest(je::remoteRunRequest(command, {})).result();
        const auto& arguments = result.command.arguments;
        QCOMPARE(arguments.value(arguments.indexOf("-L") + 1), QString("127.0.0.1:8000:127.0.0.1:8000"));
        QVERIFY(!arguments.contains("ClearAllForwardings=yes"));
        command.program = "bash; rm";
        QVERIFY(!je::startRemoteRequest(je::remoteRunRequest(command, {})).result().error.isEmpty());
    }

    void consoleProcessReturnsOutputExitCodeAndReports() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        QTemporaryDir project;
        je::RunCommand command;
        command.remote = hostFor(QDir::cleanPath(QFileInfo(project.path()).canonicalFilePath()));
        command.program = "python3";
        command.workingDirectory = command.remote->project;
        const auto run = [&](const QByteArray& mode, je::ConsoleDirectory directory) {
            qputenv("JEDITOR_REMOTE_MODE", mode);
            command.arguments = {"-m", "pytest", "--junitxml=" + directory->filePath("results.xml")};
            je::ConsoleProcess process(command, this, directory);
            QString text;
            connect(&process, &je::ConsoleProcess::received, this, [&text](const QList<je::ConsoleSpan>& spans, bool) {
                for (const auto& span : spans) {
                    text += span.text;
                }
            });
            QSignalSpy finished(&process, &je::ConsoleProcess::finished);
            if (mode == "wait") {
                [&] { QTRY_VERIFY_WITH_TIMEOUT(text.contains("running remotely"), 10000); }();
                emit process.stop();
            } else if (mode == "echo") {
                emit process.writeInput("typed early\n");
            }
            [&] { QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000); }();
            const auto last = finished.value(0);
            return std::tuple(last.value(0).toInt(), last.value(1).toBool(), last.value(2).toString(), text);
        };
        const auto directory = [] { return je::createConsoleDirectory("test").result(); };

        auto reports = directory();
        auto [code, crashed, error, text] = run("exit7", reports);
        QCOMPARE(code, 7);
        QVERIFY(!crashed);
        QVERIFY(text.contains("running remotely"));
        QVERIFY(bytesOf(reports->filePath("results.xml")).contains("test_ok"));
        QCOMPARE(bytesOf(reports->filePath("results.xml.root")), QByteArray("/srv/app"));
        QCOMPARE(clients.actions(), QByteArray("exec\ncollect\n"));

        // 連線前就打的字不會遺失 / Input typed before the connection is not lost.
        QVERIFY(std::get<3>(run("echo", directory())).contains("read typed early"));

        // 停止後不再連線取報告 / After a stop there is no further connection for reports.
        const auto before = clients.actions();
        QVERIFY(std::get<0>(run("wait", directory())) != 0);
        QCOMPARE(clients.actions().mid(before.size()), QByteArray("exec\n"));

        // 遠端給的檔名不能離開暫存資料夾 / A name from the host may not leave the temporary folder.
        reports = directory();
        QVERIFY(std::get<3>(run("escape", reports)).contains("Unexpected response"));
        QVERIFY(QDir(reports->path()).entryList(QDir::Files).isEmpty());
        QVERIFY(std::get<3>(run("corrupt", directory())).contains("checksum"));

        command.remote->root = "bad root";
        QVERIFY(!std::get<2>(run("", directory())).isEmpty());
    }

    void uploadsOnlyWhatTheRemoteDoesNotHave() {
        QTemporaryDir state;
        const QString root = state.filePath("project");
        QVERIFY(QDir().mkpath(root));
        const auto host = hostFor(QDir::cleanPath(QFileInfo(root).canonicalFilePath()));
        je::MirrorManifest manifest;
        je::MirrorOutcome outcome;
        for (const auto& name : {"same.py", "edited.py", "old.py"}) {
            je::applyMirrorFile(host.project, name, "remote", "6:1", manifest, outcome);
        }
        QCOMPARE(outcome.downloaded, QStringList({"same.py", "edited.py", "old.py"}));
        QVERIFY(writeFile(root + "/edited.py", "local edit"));
        QVERIFY(writeFile(root + "/new.py", "new"));
        // 只改時間不算改過 / A changed time alone is no edit.
        QFile same(root + "/same.py");
        QVERIFY(same.open(QIODevice::ReadWrite) && same.setFileTime(QDateTime::currentDateTime().addDays(-1), QFileDevice::FileModificationTime));
        same.close();
        QVERIFY(writeFile(je::mirrorManifestPath(host.project), je::writeMirrorManifest(manifest)));
        std::atomic_bool cancel = false;
        auto plan = je::planRemoteRun(host, {"new.py", "same.py"}, {}, cancel);
        plan.files.sort();
        QCOMPARE(plan.files, QStringList({"edited.py", "new.py"}));
        // 上傳過又改回同步時的內容：遠端是上傳的那份，所以要再送 / Uploaded, then changed back to the synchronised
        // content: the remote holds the upload, so it goes again.
        const QHash<QString, QString> record{{"edited.py", plan.stamps.value("edited.py")}, {"new.py", plan.stamps.value("new.py")}};
        QVERIFY(je::planRemoteRun(host, {}, record, cancel).files.isEmpty());
        QVERIFY(writeFile(root + "/edited.py", "remote"));
        QCOMPARE(je::planRemoteRun(host, {}, record, cancel).files, QStringList{"edited.py"});
        je::DeploymentQueue::forget(host, {"edited.py"});
    }

    void runTestsAndCoverageHappenOnTheHost() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        qputenv("JEDITOR_REMOTE_MODE", "store");
        const auto host = openMirror("flow");
        je::MainWindow window;
        window.startWith(host.project);
        QTRY_VERIFY(actionNamed(window, "Run (Shift+F10)"));
        auto* editor = window.openFile(host.project + "/src/app.py");
        QVERIFY(editor);

        // 沒存檔就按執行：先存、先上傳，再執行 / Run with an unsaved edit: save and upload first, then run.
        editor->selectAll();
        editor->insertPlainText("print('edited')\nraise SystemExit\n");
        select(window, "App");
        actionNamed(window, "Run (Shift+F10)")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(outputOf(window).contains("exit code 0"), 20000);
        QCOMPARE(clients.uploaded("src/app.py"), QByteArray("print('edited')\nraise SystemExit\n"));
        QVERIFY(clients.actions().indexOf("upload") < clients.actions().indexOf("exec"));
        auto runs = clients.runs();
        QCOMPARE(runs.size(), 1);
        QCOMPARE(runs[0].value("args").toVariant().toStringList(), QStringList({"/srv/app/src/app.py", "two words"}));
        QCOMPARE(runs[0].value("cwd").toString(), QString("/srv/app"));
        QCOMPARE(runs[0].value("env").toObject().value("MODE").toString(), QString("remote"));
        QVERIFY(runs[0].value("venv").toBool());
        QVERIFY(outputOf(window).contains("SSH dev@host.example:22"));

        // 沒有新的修改就不再上傳 / Nothing new to upload the second time.
        const auto uploads = clients.actions().count("upload");
        select(window, "Checks");
        actionNamed(window, "Run (Shift+F10)")->trigger();
        auto* tests = window.findChild<je::TestsPanel*>();
        QSignalSpy ended(tests, &je::TestsPanel::sessionEnded);
        QTRY_COMPARE_WITH_TIMEOUT(ended.size(), 1, 20000);
        QCOMPARE(ended.first().at(1).toInt(), 1);
        QCOMPARE(ended.first().at(2).toInt(), 1);
        QCOMPARE(clients.actions().count("upload"), uploads);
        QSignalSpy opened(tests, &je::TestsPanel::locationActivated);
        auto* tree = tests->findChild<QTreeWidget*>();
        const auto failed = tree->findItems("test_bad", Qt::MatchContains | Qt::MatchRecursive);
        QCOMPARE(failed.size(), 1);
        emit tree->itemDoubleClicked(failed.first(), 0);
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.first().at(0).toString(), host.project + "/src/test_app.py");
        QCOMPARE(opened.first().at(1).toInt(), 3);

        // 只重跑失敗的：目標清單跟著送過去 / Rerun only the failed one: the target list travels along.
        tests->findChild<QToolButton*>("rerunFailed")->click();
        QTRY_COMPARE_WITH_TIMEOUT(ended.size(), 2, 20000);
        const auto files = clients.runs().last().value("files").toObject();
        QCOMPARE(QByteArray::fromBase64(files.value("results.xml.targets").toString().toLatin1()), QByteArray("src/test_app.py::test_bad"));

        select(window, "App");
        auto* coverage = window.findChild<je::CoveragePanel*>();
        auto* covered = actionNamed(window, "Run with Coverage");
        QVERIFY(coverage && covered);
        covered->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!coverage->marks().isEmpty(), 20000);
        QCOMPARE(coverage->marks().size(), 2);
        QVERIFY(coverage->marks().contains(je::pathKey(host.project + "/src/app.py")));
        QVERIFY(coverage->marks().contains(je::pathKey(host.project + "/module.py")));
    }

    void clientsRunTestsOnTheHost() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        qputenv("JEDITOR_REMOTE_MODE", "store");
        const auto host = openMirror("mcp");
        je::MainWindow window;
        window.startWith(host.project);
        QTRY_VERIFY(actionNamed(window, "Run (Shift+F10)"));
        mcp_fixture::allow(window, "Read, Run Tests and Debug");
        QVERIFY(writeFile(host.project + "/src/app.py", "print('changed by an agent')\n"));
        mcp_fixture::Client client(host.project);
        const QString started = client.call("run_tests", {{"configuration", "Checks"}});
        QVERIFY2(!client.failed && started.startsWith("Started run "), qPrintable(started));
        const QString result = client.call("get_test_results", {{"wait_seconds", 15}});
        QVERIFY2(result.contains("1 passed, 1 failed") && result.contains("FAILED src/test_app.py::test_bad"), qPrintable(result));
        // 改過的檔案先送到主機才執行 / The changed file reaches the host before the run.
        QCOMPARE(clients.uploaded("src/app.py"), QByteArray("print('changed by an agent')\n"));
        QCOMPARE(clients.runs().size(), 1);

        qputenv("JEDITOR_REMOTE_MODE", "refuse");
        QVERIFY(writeFile(host.project + "/src/app.py", "print('again')\n"));
        client.call("run_tests", {{"configuration", "Checks"}});
        const QString refused = client.call("get_test_results", {{"wait_seconds", 15}});
        QVERIFY2(refused.contains("could not be uploaded"), qPrintable(refused));
        QCOMPARE(clients.runs().size(), 1);
    }

    void failedUploadsKeepTheProgramFromRunning() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        qputenv("JEDITOR_REMOTE_MODE", "refuse");
        const auto host = openMirror("refused");
        QVERIFY(writeFile(host.project + "/src/app.py", "changed outside the editor"));
        je::MainWindow window;
        window.startWith(host.project);
        QTRY_VERIFY(actionNamed(window, "Run (Shift+F10)"));
        select(window, "App");
        actionNamed(window, "Run (Shift+F10)")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains("Not started"), 20000);
        QVERIFY(clients.runs().isEmpty());
        QVERIFY(!clients.actions().contains("exec"));
    }

    void testsWithoutPytestUseTheEmbeddedRunnerOnTheHost() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        qputenv("JEDITOR_REMOTE_MODE", "nopytest");
        const auto host = openMirror("unittest");
        je::MainWindow window;
        window.startWith(host.project);
        QTRY_VERIFY(actionNamed(window, "Run (Shift+F10)"));
        select(window, "Any tests");
        QSignalSpy ended(window.findChild<je::TestsPanel*>(), &je::TestsPanel::sessionEnded);
        actionNamed(window, "Run (Shift+F10)")->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(ended.size(), 1, 20000);
        const auto spec = clients.runs().value(0);
        const auto arguments = spec.value("args").toVariant().toStringList();
        QVERIFY(arguments.first().startsWith("/tmp/jeditor-"));
        QVERIFY(arguments.first().endsWith("/jeditor_test_runner.py"));
        QVERIFY(arguments.contains("--mode=unittest"));
        QVERIFY(spec.value("files").toObject().contains("jeditor_test_runner.py"));
        QVERIFY(clients.actions().startsWith("lsp\nprobe\n") || clients.actions().startsWith("probe\n"));
    }

    void debuggingAConfigurationSendsItsWholeCommand() {
        remote_fixture::Clients clients;
        QVERIFY(clients.install());
        QTemporaryDir project;
        je::DebugLaunch launch;
        launch.remote = hostFor(QDir::cleanPath(QFileInfo(project.path()).canonicalFilePath()));
        je::RunCommand command;
        command.remote = launch.remote;
        command.program = "python3";
        command.workingDirectory = command.remote->project + "/src";
        command.arguments = {"-m", "pytest", command.remote->project + "/tests"};
        command.environment.insert("MODE", "debug");
        launch.remoteCommand = command;
        je::BreakpointStore breakpoints;
        je::DebugSession session(&breakpoints);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QVERIFY(session.start(launch));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
        QVERIFY(session.errorOutput().contains("No module named debugpy"));
        const auto runs = clients.runs();
        QCOMPARE(runs.size(), 1);
        QCOMPARE(runs[0].value("args").toVariant().toStringList(), QStringList({"-m", "pytest", "/srv/app/tests"}));
        QCOMPARE(runs[0].value("cwd").toString(), QString("/srv/app/src"));
        QCOMPARE(runs[0].value("env").toObject().value("MODE").toString(), QString("debug"));
    }

    // 在真的 Linux 容器裡跑：專案的 .venv、測試報告、覆蓋率、輸入、停止與除錯。只有 JEDITOR_TEST_DOCKER=1 才執行，
    // 會下載 python:3.12-alpine 與 pytest、coverage、debugpy。
    // Run in a real Linux container: the project's .venv, test reports, coverage, input, stopping and debugging. It needs
    // JEDITOR_TEST_DOCKER=1 and downloads python:3.12-alpine plus pytest, coverage and debugpy.
    void realContainerRunsTestsCoverageAndDebugs() {
        if (qEnvironmentVariable("JEDITOR_TEST_DOCKER") != "1") {
            QSKIP("Set JEDITOR_TEST_DOCKER=1 to run in a local container.");
        }
        const QString name = "jeditor-run-test";
        docker({"rm", "-f", name});
        QVERIFY(docker({"run", "-d", "--name", name, "python:3.12-alpine", "sleep", "900"}));
        const auto cleanup = qScopeGuard([&] { docker({"rm", "-f", name}); });
        QVERIFY(docker({"exec", name, "sh", "-c", "mkdir -p /srv/app && python3 -m venv /srv/app/.venv"}));
        QTemporaryDir project;
        auto host = hostFor(QDir::cleanPath(QFileInfo(project.path()).canonicalFilePath()));
        host.kind = je::RemoteHost::Kind::Docker;
        host.address = name;
        QVERIFY(writeFile(host.project + "/src/app.py", "def add(a, b):\n    return a + b\n\n\ndef unused():\n    return 1\n"));
        QVERIFY(writeFile(host.project + "/tests/test_app.py", "from app import add\n\n\ndef test_ok():\n    assert add(1, 2) == 3\n\n\n"
                                                               "def test_bad():\n    assert add(1, 2) == 4\n"));
        QVERIFY(writeFile(host.project + "/ask.py", "import os, sys\nprint(input('?'), os.environ['MODE'], sys.prefix, os.getcwd())\n"
                                                    "sys.exit(5)\n"));
        QVERIFY(writeFile(host.project + "/spin.py", "import subprocess, sys, time\nprint('up', flush=True)\n"
                                                     "subprocess.run([sys.executable, '-c', 'import time; time.sleep(987)'])\n"));
        std::atomic_bool cancel = false;
        je::DeploymentQueue queue;
        QSignalSpy uploaded(&queue, &je::DeploymentQueue::finished);
        queue.upload(host, je::planDeployment(host, {"src/app.py", "tests/test_app.py", "ask.py", "spin.py"}, {}, cancel));
        QTRY_COMPARE_WITH_TIMEOUT(uploaded.size(), 1, 60000);
        QVERIFY2(uploaded.first().at(1).toInt() == 0, qPrintable(uploaded.first().at(2).toString()));

        // 找到並安裝到專案的 .venv / Found in, and installed into, the project's .venv.
        QString error;
        QVERIFY(!je::remoteHasPytest(host, cancel, &error));
        QVERIFY2(error.isEmpty(), qPrintable(error));
        for (const auto& package : {"pytest", "coverage", "debugpy"}) {
            je::RemoteRequest request{host, Action::Install, {}};
            request.package = package;
            const auto result = je::startRemoteRequest(request).result();
            QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        }
        QVERIFY(je::remoteHasPytest(host, cancel, &error));

        je::RunCommand command;
        command.remote = host;
        command.program = host.python;
        command.workingDirectory = host.project;
        command.environment.insert("MODE", "remote");
        command.environment.insert("PYTHONPATH", host.project + "/src");
        command.arguments = {host.project + "/ask.py"};
        auto [code, text] = run(command, {}, "hello\n");
        QCOMPARE(code, 5);
        QCOMPARE(text.trimmed(), QString("?hello remote /srv/app/.venv /srv/app"));

        auto reports = je::createConsoleDirectory("test").result();
        const auto data = reports->filePath(".coverage");
        auto tests = command;
        tests.arguments = je::prepareTestInvocation({"-m", "pytest", "tests"}, {}, reports->filePath("results.xml")).arguments;
        QCOMPARE(run(tests, reports).first, 1);
        const auto toLocal = [&](const QString& path) { return je::localOutputPath(command, path); };
        const auto report = je::readTestReport(reports->filePath("results.xml"), cancel, host.project, toLocal);
        QCOMPARE(report.summary.passed, 1);
        QCOMPARE(report.failed, QStringList{"tests/test_app.py::test_bad"});

        auto covered = command;
        covered.arguments = {"-m", "pytest", "tests"};
        covered = je::withCoverage({}, covered, data);
        QCOMPARE(run(covered, reports).first, 1);
        QVERIFY(QFile::exists(data));
        covered.arguments = je::coverageJsonArguments(data, reports->filePath("coverage.json"));
        QCOMPARE(run(covered, reports).first, 0);
        const auto snapshot = je::readCoverageSnapshot(reports->filePath("coverage.json"), host.project, host.project, cancel, toLocal);
        QCOMPARE(snapshot.marks.value(je::pathKey(host.project + "/src/app.py")).value(5), je::CoverageMark::Missing);
        QVERIFY(output({"exec", name, "ls", "/tmp"}).trimmed().isEmpty());

        // 停止會結束遠端的整棵程序樹 / Stopping ends the whole process tree on the host.
        auto spin = command;
        spin.arguments = {host.project + "/spin.py"};
        QVERIFY(run(spin, {}, {}, "up").first != 0);
        QTRY_VERIFY_WITH_TIMEOUT(!output({"exec", name, "ps", "-o", "args"}).contains("987"), 15000);

        debugInContainer(host, command);
    }

    void clientAndUserShareASessionInARealContainer() {
        if (qEnvironmentVariable("JEDITOR_TEST_DOCKER") != "1") {
            QSKIP("Set JEDITOR_TEST_DOCKER=1 to run in a local container.");
        }
        const QString name = "jeditor-shared-debug-test";
        docker({"rm", "-f", name});
        QVERIFY(docker({"run", "-d", "--name", name, "python:3.12-alpine", "sleep", "900"}));
        const auto cleanup = qScopeGuard([&] { docker({"rm", "-f", name}); });
        QVERIFY(docker({"exec", name, "sh", "-c", "mkdir -p /srv/app/src && python3 -m venv /srv/app/.venv && /srv/app/.venv/bin/pip install -q debugpy"}));
        const auto host = openMirror("shared-debug", name);
        QVERIFY(writeFile(host.project + "/src/app.py", "def share(total, people):\n    return total / people\n\n\nfor count in (3, 0):\n    print(share(6, count))\n"));
        je::MainWindow window;
        window.show();
        window.startWith(host.project);
        mcp_fixture::allow(window, "Read, Run Tests and Debug");
        auto* shared = window.findChild<je::SharedDebug*>();
        mcp_fixture::Client client(host.project);
        // 代理停在錯誤處 / The client stops at the error.
        QString state = client.call("start_debugging", {{"target", "src/app.py"}, {"wait_seconds", 15}});
        for (int i = 0; i < 4 && !state.contains("ZeroDivisionError"); ++i) {
            state = client.call("get_debug_state", {{"wait_seconds", 15}});
        }
        QVERIFY2(state.contains("ZeroDivisionError") && state.contains("src/app.py:2") && state.contains("people = 0"), qPrintable(state));
        // 人接手查看，再交還 / The user takes over, looks, and hands back.
        shared->takeOver();
        QTRY_COMPARE(window.findChildren<je::CodeEditor*>().size(), 1);
        QVERIFY(client.call("evaluate", {{"expression", "total"}}).contains("The user has taken over"));
        shared->handBack();
        // 代理繼續 / The client goes on.
        QCOMPARE(client.call("evaluate", {{"expression", "total"}}), QString("6"));
        const QString ended = client.call("debug_control", {{"action", "continue"}, {"wait_seconds", 15}});
        QVERIFY2(ended.contains("The program has ended."), qPrintable(ended));
        QVERIFY(!shared->isActive());
    }

private:
    static QByteArray output(const QStringList& arguments) {
        QProcess process;
        process.start("docker", arguments);
        process.waitForFinished(300000);
        return process.exitCode() == 0 ? process.readAllStandardOutput() : QByteArray("<failed>");
    }

    static bool docker(const QStringList& arguments) { return output(arguments) != "<failed>"; }

    std::pair<int, QString> run(const je::RunCommand& command, const je::ConsoleDirectory& directory, const QByteArray& input = {},
                                const QString& stopAfter = {}) {
        je::ConsoleProcess process(command, this, directory);
        QString text;
        connect(&process, &je::ConsoleProcess::received, this, [&](const QList<je::ConsoleSpan>& spans, bool) {
            for (const auto& span : spans) {
                text += span.text;
            }
            if (!stopAfter.isEmpty() && text.contains(stopAfter)) {
                emit process.stop();
            }
        });
        QSignalSpy finished(&process, &je::ConsoleProcess::finished);
        if (!input.isEmpty()) {
            emit process.writeInput(input);
        }
        [&] { QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 60000); }();
        return {finished.value(0).value(0).toInt(), text};
    }

    // 以模組方式除錯 pytest，停在本機檔案的中斷點 / Debug pytest as a module and stop at a breakpoint set in the local file.
    void debugInContainer(const je::RemoteHost& host, je::RunCommand command) {
        je::BreakpointStore breakpoints;
        breakpoints.toggle(host.project + "/src/app.py", 1);
        je::DebugSession session(&breakpoints);
        QSignalSpy finished(&session, &je::DebugSession::finished);
        QSignalSpy shown(&session, &je::DebugSession::locationReached);
        command.arguments = {"-m", "pytest", "tests"};
        je::DebugLaunch launch;
        launch.remote = host;
        launch.remoteCommand = command;
        QVERIFY(session.start(launch));
        QTRY_VERIFY2_WITH_TIMEOUT(!shown.isEmpty(), qPrintable(session.errorOutput()), 60000);
        QCOMPARE(je::pathKey(shown.first().at(0).toString()), je::pathKey(host.project + "/src/app.py"));
        QCOMPARE(shown.first().at(1).toInt(), 1);
        session.stop();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
    }

    // 一個已同步過的鏡像專案，帶著幾個執行設定 / A synchronised mirror project with a few run configurations.
    /// container 有名稱時，遠端是這個 Docker 容器 / With a container name, the remote is that Docker container.
    je::RemoteHost openMirror(const QString& id, const QString& container = {}) {
        const QString root = settings_.filePath("remote/" + id + "/app");
        QDir().mkpath(root);
        auto host = hostFor(QDir::cleanPath(QFileInfo(root).canonicalFilePath()));
        if (!container.isEmpty()) {
            host.kind = je::RemoteHost::Kind::Docker;
            host.address = container;
        }
        je::MirrorManifest manifest;
        je::MirrorOutcome outcome;
        for (const auto& name : {"module.py", "src/app.py", "src/test_app.py"}) {
            je::applyMirrorFile(host.project, name, "print('synchronised')\n", "1:1", manifest, outcome);
        }
        writeFile(je::mirrorManifestPath(host.project), je::writeMirrorManifest(manifest));
        je::saveRemoteHosts(host.project, {host});
        je::RunConfig app{.name = "App", .target = "src/app.py", .parameters = "\"two words\"", .environment = "MODE=remote",
                          .interpreter = "C:/Local/python.exe"};
        const je::RunConfig checks{.name = "Checks", .kind = je::RunConfig::Kind::Pytest, .target = "src"};
        const je::RunConfig any{.name = "Any tests", .kind = je::RunConfig::Kind::Tests, .target = "src"};
        const auto settings = je::openSettings();
        const QString group = je::projectGroup(host.project) + u'/';
        settings->setValue(group + "runConfigs", QJsonDocument(je::runConfigsToJson({app, checks, any})).toJson(QJsonDocument::Compact));
        settings->setValue(group + "deploymentHost", host.name);
        settings->setValue(group + "deploymentAutoUpload", true);
        return host;
    }

    static void select(je::MainWindow& window, const QString& name) {
        for (auto* box : window.findChildren<QComboBox*>()) {
            if (const int index = box->findData(name); index >= 0) {
                box->setCurrentIndex(index);
                emit box->activated(index);
            }
        }
    }

    QTemporaryDir settings_;
    QString directory_;
};

int main(int argc, char* argv[]) {
    if (qEnvironmentVariableIsSet("JEDITOR_REMOTE_LOG")) {
        QCoreApplication app(argc, argv);
        if (remote_fixture::isClient()) {
            return remote_fixture::clientMain();
        }
    }
    QApplication app(argc, argv);
    TestRemoteRun test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_remote_run.moc"
