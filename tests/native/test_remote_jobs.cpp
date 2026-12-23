#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "RemoteCliFixture.h"

#include <QProcess>
#include <QtTest>

namespace {

using Action = je::RemoteRequest::Action;

QByteArray bytesOf(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool writeFile(const QString& path, const QByteArray& data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

}  // namespace

class TestRemoteJobs : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(clients_.install());
        QVERIFY(project_.isValid());
    }

    void init() {
        qunsetenv("JEDITOR_REMOTE_MODE");
        host_ = {};
        host_.project = project_.path();
        host_.name = "Example";
        host_.address = "dev@host.example";
        host_.port = 2222;
        host_.root = "/srv/project dir";
    }

    void preparesStrictSshWithEncodedPathAndNoAutomaticRun() {
        const QString path = "你好 '$(date).py";
        QVERIFY(writeFile(project_.filePath(path), "print('local')"));
        const auto actions = clients_.actions();
        const QStringList arguments{"two words", "-x", "'; print", "$(date)"};
        const auto result = je::startRemoteRequest({host_, Action::Run, path, arguments}).result();
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        const auto& command = result.command;
        QCOMPARE(command.program, clients_.command("ssh"));
        QCOMPARE(clients_.actions(), actions);
        const auto args = command.arguments;
        QVERIFY(args.contains("BatchMode=yes"));
        QVERIFY(args.contains("StrictHostKeyChecking=yes"));
        QVERIFY(args.contains("ClearAllForwardings=yes"));
        QVERIFY(args.contains("ForwardAgent=no"));
        QVERIFY(args.contains("UpdateHostKeys=no"));
        QVERIFY(args.contains("2222"));
        QVERIFY(args.contains(host_.address));
        QVERIFY(args.contains("-F"));
        QCOMPARE(args.at(args.indexOf("-F") + 1), QString("none"));
        QCOMPARE(command.environment.value("SSH_ASKPASS_REQUIRE"), QString("never"));
        QVERIFY(command.nativeArguments.isEmpty());
        QVERIFY(!args.join(' ').contains("$(date)"));
        QVERIFY(!args.join(' ').contains(host_.root));
        const auto json = QJsonDocument::fromJson(QByteArray::fromBase64(args.last().toLatin1())).object();
        QCOMPARE(json.value("path").toString(), path);
        QCOMPARE(json.value("args").toArray(), QJsonArray::fromStringList(arguments));
    }

    void dockerAlwaysUsesTheLocalContextAndExplicitArgumentList() {
        host_.kind = je::RemoteHost::Kind::Docker;
        host_.address = "test-container";
        const auto path = QStringLiteral("task.py");
        QVERIFY(writeFile(project_.filePath(path), "print('local')"));
        auto result = request(Action::Run, path);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.command.program, clients_.command("docker"));
        const QStringList prefix{"--context", "default", "exec", "-i", host_.address, "python3", "-I", "-S", "-c"};
        QCOMPARE(result.command.arguments.mid(0, prefix.size()), prefix);
        QVERIFY(!result.command.environment.contains("DOCKER_HOST"));
        QVERIFY(!result.command.environment.contains("DOCKER_CONTEXT"));
        QCOMPARE(request(Action::List).entries.size(), 2);
    }

    // 容器主機照 Docker 分頁的引擎設定：選 Podman 就用 podman exec，且不帶 Docker 才有的 --context
    // A container host follows the Docker tab's engine setting: Podman means podman exec, without Docker's --context.
    void containerHostUsesPodmanWhenChosen() {
        QCOMPARE(je::containerExecArguments(je::ContainerEngine::Podman, "box"), QStringList({"exec", "-i", "box"}));
        QCOMPARE(je::containerExecArguments(je::ContainerEngine::Docker, "box").mid(0, 2), QStringList({"--context", "default"}));
        const QString podman = QFileInfo(clients_.command("docker")).dir().filePath(remote_fixture::cliName("podman"));
        QVERIFY(QFileInfo::exists(podman) || QFile::copy(clients_.command("docker"), podman));
        host_.kind = je::RemoteHost::Kind::Docker;
        host_.address = "test-container";
        QVERIFY(writeFile(project_.filePath("task.py"), "print('local')"));
        qputenv("CONTAINER_HOST", "ssh://elsewhere");
        je::openSettings()->setValue(QLatin1String(je::kContainerEngineKey), "podman");
        const auto chosen = request(Action::Run, "task.py");
        je::openSettings()->remove(QLatin1String(je::kContainerEngineKey));
        const auto automatic = request(Action::Run, "task.py");
        qunsetenv("CONTAINER_HOST");
        QVERIFY2(chosen.error.isEmpty(), qPrintable(chosen.error));
        QCOMPARE(QFileInfo(chosen.command.program).fileName(), QFileInfo(podman).fileName());
        const QStringList prefix{"exec", "-i", host_.address, "python3", "-I", "-S", "-c"};
        QCOMPARE(chosen.command.arguments.mid(0, prefix.size()), prefix);
        QVERIFY(!chosen.command.environment.contains("CONTAINER_HOST"));
        // 自動時先找 docker / Automatic tries docker first.
        QCOMPARE(automatic.command.program, clients_.command("docker"));
    }

    void clientLookupSkipsTheProjectAndRelativePathEntries() {
        const auto original = qgetenv("PATH");
        const auto shadow = project_.filePath(remote_fixture::cliName("ssh"));
        QVERIFY(QFile::copy(clients_.command("ssh"), shadow));
        QVERIFY(writeFile(project_.filePath("probe.py"), "pass"));
        qputenv("PATH", (QStringLiteral(".") + QDir::listSeparator() + project_.path() + QDir::listSeparator()).toLocal8Bit()
                            + original);
        const auto command = request(Action::Run, "probe.py").command;
        qputenv("PATH", original);
        QCOMPARE(command.program, clients_.command("ssh"));
    }

    void embeddedBridgeRunsInIsolatedPythonAndRejectsUnsupportedHosts() {
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        QVERIFY(QFileInfo(python).isFile());
        QVERIFY(writeFile(project_.filePath("local.py"), "print('ok')"));
        const auto command = request(Action::Run, "local.py").command;
        QVERIFY(!command.program.isEmpty());
        auto args = command.arguments.mid(command.arguments.indexOf("-I"));
        QCOMPARE(args.size(), 5);
        QVERIFY(args[3].startsWith(u'\'') && args[3].endsWith(u'\''));
        args[3] = args[3].mid(1, args[3].size() - 2);
        QVERIFY(!args[3].contains(u'\''));
        QJsonObject probe{{"root", project_.path()}, {"action", "list"}, {"path", ""}};
#ifdef Q_OS_WIN
        probe.insert("root", "/project");
#endif
        args.last() = QString::fromLatin1(QJsonDocument(probe).toJson(QJsonDocument::Compact).toBase64());
        QProcess process;
        process.start(python, args);
        QVERIFY(process.waitForFinished(10000));
        const auto response = QJsonDocument::fromJson(process.readAllStandardOutput()).object();
        QCOMPARE(response.value("jeditor").toInt(), 1);
#ifdef Q_OS_WIN
        QCOMPARE(response.value("error").toString(), QString("platform"));
#else
        QVERIFY(response.value("entries").isArray());
#endif
    }

    void listsInBackgroundAndRejectsUntrustedReplies() {
        const auto result = request(Action::List);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.pythonVersion, QString("3.12.0"));
        QCOMPARE(result.entries.size(), 2);
        QCOMPARE(result.entries.first().name, QString("src"));
        QVERIFY(result.entries.first().directory);
        for (const auto& mode : {"escape", "noisy", "fail"}) {
            qputenv("JEDITOR_REMOTE_MODE", mode);
            const auto rejected = request(Action::List);
            QVERIFY2(!rejected.error.isEmpty(), mode);
            QVERIFY(!rejected.error.contains("sentinel"));
            QVERIFY(rejected.entries.isEmpty());
        }
    }

    void listsTheTreeAndFetchesSeveralFilesAtOnce() {
        const auto tree = request(Action::Tree);
        QVERIFY2(tree.error.isEmpty(), qPrintable(tree.error));
        QCOMPARE(tree.files.size(), 2);
        QCOMPARE(tree.files.at(1).name, QString("src/app.py"));
        je::RemoteRequest fetch{host_, Action::Fetch, {}};
        fetch.paths = QStringList{"module.py", "src/app.py", "gone.py"};
        const auto result = je::startRemoteRequest(fetch).result();
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.fetched.size(), 3);
        QCOMPARE(result.fetched.at(0).data, remote_fixture::content());
        QCOMPARE(result.fetched.at(1).data, QByteArray("print('app')\n"));
        QVERIFY(!result.fetched.at(2).error.isEmpty());
        for (const auto& mode : {"escape", "corrupt"}) {
            qputenv("JEDITOR_REMOTE_MODE", mode);
            QVERIFY2(!je::startRemoteRequest(fetch).result().error.isEmpty(), mode);
            QVERIFY2(!request(Action::Tree).error.isEmpty() || QByteArray(mode) == "corrupt", mode);
        }
        qunsetenv("JEDITOR_REMOTE_MODE");
        fetch.paths = QStringList{"../outside.py"};
        QVERIFY(!je::startRemoteRequest(fetch).result().error.isEmpty());
    }

    void languageServerRunsThroughStrictSshWithThePathMap() {
        QString error;
        const auto command = je::remoteLanguageServerCommand(host_, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(command.first().endsWith("ssh.exe") || command.first().endsWith("ssh"));
        QVERIFY(command.contains("BatchMode=yes") && command.contains("StrictHostKeyChecking=yes"));
        const auto payload = QJsonDocument::fromJson(QByteArray::fromBase64(command.last().toLatin1())).object();
        QCOMPARE(payload.value("action").toString(), QString("lsp"));
        QCOMPARE(payload.value("root").toString(), host_.root);
        QCOMPARE(payload.value("local").toString(), host_.project);
        host_.kind = je::RemoteHost::Kind::Docker;
        host_.address = "container";
        host_.user = "dev";
        host_.environment.insert("TOKEN", "sentinel-secret");
        QProcessEnvironment environment;
        const auto inside = je::remoteLanguageServerCommand(host_, &error, &environment);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(inside.join(u' ').contains("exec -i -u dev -e TOKEN container python3"));
        QVERIFY(!inside.join(u' ').contains("sentinel-secret"));
        QCOMPARE(environment.value("TOKEN"), QString("sentinel-secret"));
        host_.user = "-v /:/host";
        QVERIFY(je::remoteLanguageServerCommand(host_, &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void probeReportsTheBoardPythonAndDebugpy() {
        const auto result = request(Action::Probe);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(result.boardModel, QString("Raspberry Pi 4 Model B Rev 1.4"));
        QCOMPARE(result.machine, QString("aarch64"));
        QCOMPARE(result.pythonVersion, QString("3.11.2"));
        QVERIFY(!result.debugpy);
        QVERIFY(result.rootExists);
        const auto summary = je::probeSummary(result);
        QVERIFY(summary.contains("Raspberry Pi 4 Model B Rev 1.4") && summary.contains("3.11.2"));
        QVERIFY(summary.contains("debugpy"));
        QVERIFY(!request(Action::Probe, "main.py").error.isEmpty());
    }

    void installExplainsTheAptRouteForSystemManagedPython() {
        QVERIFY(request(Action::Install).error.isEmpty());
        qputenv("JEDITOR_REMOTE_MODE", "managed");
        const auto error = request(Action::Install).error;
        QVERIFY2(error.contains("sudo apt install python3-debugpy"), qPrintable(error));
    }

    void debugOnlyPreparesTheCommandAndMapsTheProject() {
        QVERIFY(writeFile(project_.filePath("blink.py"), "print('local')"));
        const auto before = clients_.actions();
        const QStringList arguments{"--pin", "17"};
        const auto result = je::startRemoteRequest({host_, Action::Debug, "blink.py", arguments}).result();
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QCOMPARE(clients_.actions(), before);
        QCOMPARE(result.command.program, clients_.command("ssh"));
        QVERIFY(result.command.arguments.contains("BatchMode=yes"));
        const auto json = QJsonDocument::fromJson(QByteArray::fromBase64(result.command.arguments.last().toLatin1())).object();
        QCOMPARE(json.value("action").toString(), QString("debug"));
        QCOMPARE(json.value("path").toString(), QString("blink.py"));
        QCOMPARE(json.value("args").toArray(), QJsonArray::fromStringList(arguments));
        QVERIFY(!request(Action::Debug, "../blink.py").error.isEmpty());
        const auto attach = je::remoteDebugAttachArguments(host_);
        QCOMPARE(attach.value("request").toString(), QString("attach"));
        QVERIFY(!attach.contains("connect"));
        const auto mapping = attach.value("pathMappings").toArray().first().toObject();
#ifdef Q_OS_WIN
        QCOMPARE(attach.value("clientOS").toString(), QString("windows"));
#else
        QCOMPARE(attach.value("clientOS").toString(), QString("unix"));
#endif
        QCOMPARE(mapping.value("localRoot").toString(), QDir::toNativeSeparators(project_.path()));
        QCOMPARE(mapping.value("remoteRoot").toString(), host_.root);
    }

    void invalidPathsAndOversizedSourcesNeverStartAClient() {
        const auto before = clients_.actions();
        for (const auto& path : {"../run.py", "dir/../test", "file:stream", "src/.env", "/project/file.py"}) {
            for (const auto action : {Action::Run, Action::List, Action::Upload, Action::Download}) {
                QVERIFY(!request(action, path).error.isEmpty());
            }
        }
        QVERIFY(writeFile(project_.filePath("large.bin"), QByteArray(je::RemoteRequest::kMaxBytes + 1, 'x')));
        QVERIFY(!request(Action::Upload, "large.bin").error.isEmpty());
        QVERIFY(!request(Action::Run, "large.bin").error.isEmpty());
        host_.address = "-oUnsafe";
        QVERIFY(!request(Action::List).error.isEmpty());
        QCOMPARE(clients_.actions(), before);
    }

    void transfersExactBytesAndPreservesExistingContentOnCorruption() {
        const auto path = QStringLiteral("data.bin");
        const auto local = project_.filePath(path);
        QVERIFY(writeFile(local, remote_fixture::content()));
        const auto uploaded = request(Action::Upload, path);
        QVERIFY2(uploaded.error.isEmpty(), qPrintable(uploaded.error));
        QCOMPARE(uploaded.transferred, remote_fixture::content().size());
        QVERIFY(writeFile(local, "existing"));
        qputenv("JEDITOR_REMOTE_MODE", "corrupt");
        QVERIFY(!request(Action::Download, path).error.isEmpty());
        QCOMPARE(bytesOf(local), QByteArray("existing"));
        qunsetenv("JEDITOR_REMOTE_MODE");
        const auto downloaded = request(Action::Download, path);
        QVERIFY2(downloaded.error.isEmpty(), qPrintable(downloaded.error));
        QCOMPARE(downloaded.transferred, remote_fixture::content().size());
        QCOMPARE(bytesOf(local), remote_fixture::content());
    }

    void concurrentEditWinsBeforeDownloadCommits() {
        const auto path = QStringLiteral("changed.txt");
        const auto local = project_.filePath(path);
        QVERIFY(writeFile(local, "old"));
        const auto calls = clients_.actions();
        qputenv("JEDITOR_REMOTE_MODE", "delay");
        auto future = je::startRemoteRequest({host_, Action::Download, path});
        QTRY_VERIFY_WITH_TIMEOUT(clients_.actions() != calls, 3000);
        QVERIFY(writeFile(local, "new"));
        QTRY_VERIFY_WITH_TIMEOUT(future.isFinished(), 3000);
        QVERIFY(!future.result().error.isEmpty());
        QCOMPARE(bytesOf(local), QByteArray("new"));
    }

    void cancellationRetiresClientAndNeverWritesTheDownload() {
        const auto path = QStringLiteral("cancelled.bin");
        const auto calls = clients_.actions();
        qputenv("JEDITOR_REMOTE_MODE", "slow");
        auto download = je::startRemoteRequest({host_, Action::Download, path});
        QTRY_VERIFY_WITH_TIMEOUT(clients_.actions() != calls, 3000);
        QVERIFY(!download.isFinished());
        qunsetenv("JEDITOR_REMOTE_MODE");
        auto list = je::startRemoteRequest({host_, Action::List});
        QTRY_VERIFY_WITH_TIMEOUT(list.isFinished(), 3000);
        QCOMPARE(list.result().entries.size(), 2);
        QVERIFY(!download.isFinished());
        download.cancel();
        QTRY_VERIFY_WITH_TIMEOUT(download.isFinished(), 3000);
        QVERIFY(download.isCanceled());
        QVERIFY(!QFileInfo::exists(project_.filePath(path)));
    }

private:
    je::RemoteResult request(Action action, const QString& path = {}) const {
        return je::startRemoteRequest({host_, action, path}).result();
    }

    remote_fixture::Clients clients_;
    QTemporaryDir project_;
    je::RemoteHost host_;
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (remote_fixture::isClient()) {
        return remote_fixture::clientMain();
    }
    TestRemoteJobs test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_remote_jobs.moc"
