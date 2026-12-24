#include "core/Deployment.h"
#include "core/PlainUploads.h"
#include "ui/DeploymentQueue.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRandomGenerator>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QtTest>

namespace {

void write(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

je::RemoteHost host(const QString& project, je::RemoteHost::Kind kind = je::RemoteHost::Kind::Ssh) {
    je::RemoteHost result;
    result.kind = kind;
    result.name = "staging";
    result.address = kind == je::RemoteHost::Kind::Docker ? "no-such-container-for-tests" : "deploy@example.invalid";
    result.project = QDir::cleanPath(project);
    result.root = "/srv/app";
    return result;
}

constexpr int kTransferTimeoutMs = 60000;
constexpr char kSftpProgram[] = "JEDITOR_TEST_SFTP";
constexpr char kSftpOptions[] = "JEDITOR_TEST_SFTP_OPTIONS";
constexpr char kFtpPassword[] = "p@ss \"word\"";

QByteArray contentOf(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<missing>");
}

/// 測試程式的副本充當 sftp：加上測試用的金鑰後交給真的 sftp，不動使用者的 ~/.ssh。
/// A copy of the test program stands in for sftp: it adds the test's keys and calls the real one, leaving the user's
/// ~/.ssh alone.
int runAsSftp(const QStringList& arguments) {
    QProcess client;
    client.setProcessChannelMode(QProcess::ForwardedChannels);
    client.setInputChannelMode(QProcess::ForwardedInputChannel);
    client.start(qEnvironmentVariable(kSftpProgram), qEnvironmentVariable(kSftpOptions).split(u'\t') + arguments);
    return client.waitForFinished(kTransferTimeoutMs) && client.exitStatus() == QProcess::NormalExit ? client.exitCode() : 1;
}

/// 只聽本機、只接受測試金鑰的臨時 SSH 伺服器。Linux 上找得到 sshd 就用；其他系統以 JEDITOR_TEST_SSHD 指定。
/// A temporary SSH server that listens on this computer only and accepts only the test's key. Linux uses the sshd it
/// finds; elsewhere JEDITOR_TEST_SSHD names one.
class SshServer {
public:
    ~SshServer() {
        qunsetenv(kSftpProgram);
        qunsetenv(kSftpOptions);
        qputenv("PATH", path_);
        server_.kill();
        server_.waitForFinished();
    }

    static QString program() {
#ifdef Q_OS_LINUX
        const QString found = QStandardPaths::findExecutable("sshd", {"/usr/sbin", "/usr/bin"});
#else
        const QString found;
#endif
        return qEnvironmentVariable("JEDITOR_TEST_SSHD", found);
    }

    bool start() {
        const QString sftp = QStandardPaths::findExecutable("sftp");
        const QString tools = QFileInfo(program()).absolutePath();
        const QString keygen = QStandardPaths::findExecutable("ssh-keygen", {tools, "/usr/bin"});
        port = QRandomGenerator::global()->bounded(20000, 60000);
        if (sftp.isEmpty() || keygen.isEmpty() || !makeKeys(keygen)) {
            return false;
        }
        const auto line = [this](const char* key, const QString& name) { return key + unixPath(folder_.filePath(name)).toUtf8() + '\n'; };
        write(folder_.filePath("config"), "Port " + QByteArray::number(port) + "\nListenAddress 127.0.0.1\nPasswordAuthentication no\n"
                                              "KbdInteractiveAuthentication no\nStrictModes no\nPidFile none\nSubsystem sftp internal-sftp\n"
                                              + line("HostKey ", "host") + line("AuthorizedKeysFile ", "user.pub"));
        write(folder_.filePath("known"), "[127.0.0.1]:" + QByteArray::number(port) + ' ' + contentOf(folder_.filePath("host.pub")));
        server_.setProcessChannelMode(QProcess::MergedChannels);
        server_.start(program(), {"-D", "-e", "-f", unixPath(folder_.filePath("config"))});
        QByteArray log;
        while (server_.waitForReadyRead(10000)) {
            log += server_.readAll();
            if (log.contains("listening")) {
                return installClient(sftp);
            }
        }
        qWarning() << log;
        return false;
    }

    QString unixPath(const QString& path) const {
#ifdef Q_OS_WIN
        return u'/' + path.left(1).toLower() + path.mid(2);
#else
        return path;
#endif
    }

    int port = 0;

private:
    bool makeKeys(const QString& keygen) {
        for (const char* name : {"host", "user"}) {
            if (QProcess::execute(keygen, {"-q", "-t", "ed25519", "-N", "", "-f", folder_.filePath(name)}) != 0) {
                return false;
            }
        }
        return true;
    }

    bool installClient(const QString& sftp) {
        const QString copy = folder_.filePath(QFileInfo(sftp).fileName());
        if (!QFile::copy(QCoreApplication::applicationFilePath(), copy)) {
            return false;
        }
        qputenv(kSftpProgram, sftp.toUtf8());
        qputenv(kSftpOptions, QStringList({"-i", folder_.filePath("user"), "-o", "UserKnownHostsFile=" + folder_.filePath("known")}).join(u'\t').toUtf8());
        qputenv("PATH", (folder_.path() + QDir::listSeparator()).toLocal8Bit() + path_);
        return true;
    }

    QTemporaryDir folder_;
    QProcess server_;
    QByteArray path_ = qgetenv("PATH");
};

/// 上傳一批檔案並等它結束 / Upload some files and wait for the end.
QList<QVariant> uploadAll(const je::RemoteHost& target, const QStringList& files, const QString& password = {}) {
    std::atomic_bool cancel = false;
    je::DeploymentQueue queue;
    QSignalSpy finished(&queue, &je::DeploymentQueue::finished);
    queue.upload(target, je::planDeployment(target, files, {}, cancel), password);
    return finished.wait(kTransferTimeoutMs) ? finished.first() : QList<QVariant>{-1, -1, "timeout"};
}

}  // namespace

class TestDeployment : public QObject {
    Q_OBJECT

private slots:
    void planUploadsOnlyChangedPortableFiles() {
        QTemporaryDir dir;
        write(dir.filePath("app.py"), "print(1)\n");
        write(dir.filePath("pkg/util.py"), "x = 1\n");
        write(dir.filePath(".env"), "SECRET=1\n");
        write(dir.filePath("big.bin"), QByteArray(je::RemoteRequest::kMaxBytes + 1, 'x'));
        const auto target = host(dir.path());
        QVERIFY(target.valid());
        const QStringList files{"app.py", "pkg/util.py", ".env", "big.bin", "missing.py"};
        std::atomic_bool cancel = false;
        const auto first = je::planDeployment(target, files, {}, cancel);
        QCOMPARE(first.files, QStringList({"app.py", "pkg/util.py"}));
        QCOMPARE(first.skipped, 3);
        QHash<QString, QString> record{{"app.py", first.stamps.value("app.py")}};
        const auto second = je::planDeployment(target, files, je::readDeploymentRecord(je::writeDeploymentRecord(record)), cancel);
        QCOMPARE(second.files, QStringList{"pkg/util.py"});
        record.insert("../escape.py", "1:1");
        QVERIFY(!je::readDeploymentRecord(je::writeDeploymentRecord(record)).contains("../escape.py"));
        cancel = true;
        QVERIFY(je::planDeployment(target, files, {}, cancel).files.isEmpty());
    }

    void failedUploadsAreReportedAndNeverRecorded() {
        QTemporaryDir dir;
        write(dir.filePath("app.py"), "print(1)\n");
        const auto target = host(dir.path(), je::RemoteHost::Kind::Docker);
        QVERIFY(target.valid());
        std::atomic_bool cancel = false;
        const auto plan = je::planDeployment(target, {"app.py"}, {}, cancel);
        je::DeploymentQueue queue;
        QSignalSpy finished(&queue, &je::DeploymentQueue::finished);
        queue.upload(target, plan);
        QVERIFY(queue.busy());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 60000);
        QCOMPARE(finished.first().at(0).toInt(), 0);
        QCOMPARE(finished.first().at(1).toInt(), 1);
        QVERIFY(finished.first().at(2).toString().startsWith("app.py: "));
        QVERIFY(je::DeploymentQueue::record(target).isEmpty());
        queue.upload(target, plan);
        queue.cancel();
        QCOMPARE(finished.size(), 2);
        QVERIFY(!queue.busy());
    }

    // 上傳到真的容器再讀回來；只有 JEDITOR_TEST_DOCKER=1 才執行，會下載 python:3.12-alpine
    // Upload into a real container and read the files back. It needs JEDITOR_TEST_DOCKER=1 and pulls python:3.12-alpine.
    void realContainerReceivesTheUpload() {
        if (qEnvironmentVariable("JEDITOR_TEST_DOCKER") != "1") {
            QSKIP("Set JEDITOR_TEST_DOCKER=1 to upload into a local container.");
        }
        const auto docker = [](const QStringList& arguments) {
            QProcess process;
            process.start("docker", arguments);
            process.waitForFinished(300000);
            return process.exitCode() == 0 ? process.readAllStandardOutput() : QByteArray("<failed>");
        };
        const QString name = "jeditor-deploy-test";
        docker({"rm", "-f", name});
        QVERIFY(docker({"run", "-d", "--name", name, "python:3.12-alpine", "sleep", "300"}) != "<failed>");
        const auto cleanup = qScopeGuard([&] { docker({"rm", "-f", name}); });
        // 遠端專案資料夾必須已存在，底下的子資料夾才會自動建立 / The remote project folder must exist; folders below it are created.
        QVERIFY(docker({"exec", name, "mkdir", "-p", "/tmp/app"}) != "<failed>");
        QTemporaryDir dir;
        write(dir.filePath("app.py"), "print('deployed')\n");
        write(dir.filePath("pkg/util.py"), "VALUE = 7\n");
        auto target = host(dir.path(), je::RemoteHost::Kind::Docker);
        target.address = name;
        target.root = "/tmp/app";
        std::atomic_bool cancel = false;
        const auto plan = je::planDeployment(target, {"app.py", "pkg/util.py"}, je::DeploymentQueue::record(target), cancel);
        QCOMPARE(plan.files.size(), 2);
        je::DeploymentQueue queue;
        QSignalSpy finished(&queue, &je::DeploymentQueue::finished);
        queue.upload(target, plan);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 120000);
        QVERIFY2(finished.first().at(1).toInt() == 0, qPrintable(finished.first().at(2).toString()));
        QCOMPARE(finished.first().at(0).toInt(), 2);
        QCOMPARE(finished.first().at(1).toInt(), 0);
        QCOMPARE(docker({"exec", name, "cat", "/tmp/app/pkg/util.py"}), QByteArray("VALUE = 7\n"));
        QCOMPARE(docker({"exec", name, "python3", "/tmp/app/app.py"}).trimmed(), QByteArray("deployed"));
        QVERIFY(je::planDeployment(target, {"app.py", "pkg/util.py"}, je::DeploymentQueue::record(target), cancel).files.isEmpty());
    }

    void uploadCommandsKeepNamesAndPasswordsApart() {
        QTemporaryDir dir;
        auto target = host(dir.path(), je::RemoteHost::Kind::Sftp);
        QCOMPARE(je::sftpBatch(target, "a b/c/[1].py"),
                 QByteArray("cd \"/srv/app\"\n-mkdir \"a b\"\n-mkdir \"a b/c\"\nput upload.bin \"a b/c/[1].py\"\n"));
        QCOMPARE(je::sftpBatch(target, {}), QByteArray("cd \"/srv/app\"\n"));
        const QStringList sftp = je::sftpArguments(target, "/usr/bin/ssh");
        QVERIFY(sftp.contains("BatchMode=yes") && sftp.contains("StrictHostKeyChecking=yes"));
        QCOMPARE(sftp.last(), target.address);
        QCOMPARE(sftp.at(sftp.size() - 2), QString("--"));
        target.kind = je::RemoteHost::Kind::Ftps;
        target.port = 21;
        const QStringList ftps = je::ftpArguments(target, "a b/#1%.py");
        QVERIFY(ftps.contains("--ssl-reqd"));
        QCOMPARE(ftps.first(), QString("--disable"));
        QCOMPARE(ftps.last(), QString("ftp://example.invalid:21/%2Fsrv/app/a%20b/%231%25.py"));
        target.port = 990;
        QVERIFY(je::ftpArguments(target, "x.py").last().startsWith("ftps://example.invalid:990/"));
        target.kind = je::RemoteHost::Kind::Ftp;
        QVERIFY(!je::ftpArguments(target, "x.py").contains("--ssl-reqd"));
        QCOMPARE(je::curlLogin(target, "a\\b\"c"), QByteArray("user = \"deploy:a\\\\b\\\"c\"\n"));
        QVERIFY(je::curlLogin(target, "a\nurl = \"http://x\"").isEmpty());
    }

    void sftpUploadsWithoutPythonOnTheHost() {
        if (SshServer::program().isEmpty()) {
            QSKIP("No SSH server to test with. Set JEDITOR_TEST_SSHD to the path of sshd.");
        }
        SshServer server;
        QVERIFY(server.start());
        QTemporaryDir dir;
        QTemporaryDir remote;
        write(dir.filePath("app.py"), "print('sftp')\n");
        write(dir.filePath("pkg/sub dir/[1] util.py"), "VALUE = 1\n");
        write(remote.filePath("app.py"), "an older and much longer version\n");
        auto target = host(dir.path(), je::RemoteHost::Kind::Sftp);
        target.address = qEnvironmentVariable(qEnvironmentVariableIsSet("USERNAME") ? "USERNAME" : "USER", "runner") + "@127.0.0.1";
        target.port = server.port;
        target.root = server.unixPath(remote.path());
        QVERIFY2(target.valid(), qPrintable(target.address + u' ' + target.root));
        auto result = uploadAll(target, {"app.py", "pkg/sub dir/[1] util.py"});
        QVERIFY2(result.at(0) == 2 && result.at(1) == 0, qPrintable(result.at(2).toString()));
        QCOMPARE(contentOf(remote.filePath("app.py")), QByteArray("print('sftp')\n"));
        QCOMPARE(contentOf(remote.filePath("pkg/sub dir/[1] util.py")), QByteArray("VALUE = 1\n"));
        auto missing = target;
        missing.root += "/none";
        result = uploadAll(missing, {"app.py"});
        QCOMPARE(result.at(1).toInt(), 1);
        QVERIFY(!QFileInfo::exists(remote.filePath("none")));
        auto stranger = target;
        stranger.address = "nobody-here@127.0.0.1";
        result = uploadAll(stranger, {"app.py"});
        QVERIFY2(result.at(2).toString().contains("could not connect"), qPrintable(result.at(2).toString()));
    }

    void ftpUploadsAndNeverSendsThePasswordInTheClearForFtps() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty()) {
            QSKIP("JEDITOR_TEST_PYTHON is not set");
        }
        QTemporaryDir dir;
        QTemporaryDir remote;
        const QString log = remote.filePath("log.txt");
        QVERIFY(QDir(remote.path()).mkpath("srv/app"));
        write(dir.filePath("app.py"), "print('ftp')\n");
        write(dir.filePath("pkg/sub dir/[1] 工具.py"), "VALUE = 2\n");
        QProcess server;
        server.start(python, {JEDITOR_FTP_FIXTURE, remote.path(), log});
        const auto stop = qScopeGuard([&server] {
            server.kill();
            server.waitForFinished();
        });
        QVERIFY(server.waitForReadyRead(kTransferTimeoutMs));
        auto target = host(dir.path(), je::RemoteHost::Kind::Ftp);
        target.address = "deploy@127.0.0.1";
        target.port = server.readLine().trimmed().toInt();
        QVERIFY(target.valid());
        auto result = uploadAll(target, {"app.py", "pkg/sub dir/[1] 工具.py"}, kFtpPassword);
        QVERIFY2(result.at(0) == 2 && result.at(1) == 0, qPrintable(result.at(2).toString()));
        QCOMPARE(contentOf(remote.filePath("srv/app/app.py")), QByteArray("print('ftp')\n"));
        QCOMPARE(contentOf(remote.filePath("srv/app/pkg/sub dir/[1] 工具.py")), QByteArray("VALUE = 2\n"));
        QVERIFY(QFile::remove(log));
        result = uploadAll(target, {"app.py", "pkg/sub dir/[1] 工具.py"}, "wrong");
        QVERIFY2(result.at(2).toString().contains("user name or password"), qPrintable(result.at(2).toString()));
        QCOMPARE(result.at(0).toInt(), 0);
        QCOMPARE(result.at(1).toInt(), 2);
        // 密碼錯只登入一次，不會每個檔案都試 / A wrong password is tried once, not once per file.
        QCOMPARE(contentOf(log).count("USER"), 1);
        auto missing = target;
        missing.root = "/srv/none";
        result = uploadAll(missing, {"app.py"}, kFtpPassword);
        QVERIFY2(result.at(2).toString().contains("remote project folder"), qPrintable(result.at(2).toString()));
        QVERIFY(!QFileInfo::exists(remote.filePath("srv/none")));
        QVERIFY(QFile::remove(log));
        target.kind = je::RemoteHost::Kind::Ftps;
        result = uploadAll(target, {"app.py"}, kFtpPassword);
        QCOMPARE(result.at(1).toInt(), 1);
        QVERIFY(contentOf(log).contains("AUTH TLS"));
        QVERIFY(!contentOf(log).contains("PASS") && !contentOf(log).contains("USER"));
    }

    void menuExplainsMissingHosts() {
        QTemporaryDir dir;
        write(dir.filePath("app.py"), "print(1)\n");
        je::MainWindow window;
        window.startWith(QDir::cleanPath(dir.path()));
        QAction* upload = nullptr;
        for (auto* action : window.findChildren<QAction*>()) {
            upload = action->text() == "Upload Changed Files…" ? action : upload;
        }
        QVERIFY(upload);
        upload->trigger();
        QTRY_VERIFY(window.statusBar()->currentMessage().contains("Remote Interpreters")
                    || window.statusBar()->currentMessage().contains("project index"));
    }
};

int main(int argc, char** argv) {
    if (qEnvironmentVariableIsSet(kSftpProgram)) {
        const QCoreApplication app(argc, argv);
        return runAsSftp(QCoreApplication::arguments().mid(1));
    }
    QApplication app(argc, argv);
    TestDeployment test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_deployment.moc"
