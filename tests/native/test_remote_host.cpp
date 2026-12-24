#include "core/RemoteHost.h"
#include "core/Settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

class TestRemoteHost : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(settings_.isValid());
        QVERIFY(project_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", settings_.path().toUtf8());
    }

    void savesOnlyValidProfilesForThisProject() {
        auto ssh = host();
        auto container = host();
        container.kind = je::RemoteHost::Kind::Docker;
        container.address = "app-1";
        container.name = "Local container";
        QVERIFY(ssh.valid());
        QVERIFY(container.valid());
        const QList<je::RemoteHost> valid{ssh, container};
        auto secret = ssh;
        secret.address = "user:secret@example.org";
        auto other = ssh;
        other.project = settings_.path();
        auto duplicate = ssh;
        duplicate.address = "stranger@work.example";
        je::saveRemoteHosts(project_.path(), {ssh, secret, container, other, duplicate});
        QCOMPARE(je::remoteHosts(project_.path()), valid);
        QVERIFY(je::remoteHosts(settings_.path()).isEmpty());
        QVERIFY(je::remoteHosts(QString()).isEmpty());
        for (const auto& key : je::openSettings()->allKeys()) {
            QVERIFY(!je::openSettings()->value(key).toByteArray().contains("secret"));
        }
        je::saveRemoteHosts(project_.path(), {});
        QVERIFY(je::remoteHosts(project_.path()).isEmpty());
    }

    void uploadOnlyHostsStayOutOfTheInterpreters() {
        QList<je::RemoteHost> hosts{host()};
        for (const auto kind : {je::RemoteHost::Kind::Sftp, je::RemoteHost::Kind::Ftp, je::RemoteHost::Kind::Ftps}) {
            auto upload = host();
            upload.kind = kind;
            upload.python = je::RemoteHost{}.python;
            upload.name = QStringLiteral("Upload %1").arg(static_cast<int>(kind));
            QVERIFY(upload.valid() && upload.uploadOnly());
            QCOMPARE(upload.needsPassword(), kind != je::RemoteHost::Kind::Sftp);
            hosts.append(upload);
        }
        je::saveRemoteHosts(project_.path(), hosts);
        QCOMPARE(je::deploymentHosts(project_.path()), hosts);
        QCOMPARE(je::remoteHosts(project_.path()), QList<je::RemoteHost>{hosts.first()});
        QVERIFY(hosts.at(1).destination().startsWith("SFTP ") && hosts.at(3).destination().startsWith("FTPS "));
        hosts[1].address = "-oProxyCommand=cmd";
        QVERIFY(!hosts.at(1).valid());
        je::saveRemoteHosts(project_.path(), {});
    }

    void refusesCommandsInsteadOfHostnamesOrInterpreters() {
        auto profile = host();
        for (const auto& address : {"-oProxyCommand=cmd", "user@", "a@host name", "user:pass@host", "ssh://host",
                                   "user@host\n", "user@../host", "host;cmd", "a@-p", "@host", "user@@host"}) {
            profile.address = address;
            QVERIFY2(!profile.valid(), address);
        }
        profile = host();
        for (const auto& python : {"", "-c", "python 3", "python;open", "python3\n", "./bin/python", "/usr/../bin/python",
                                  "$(sh)", "/usr/bin/python '", "C:/Python/python.exe", "python3&&"}) {
            profile.python = python;
            QVERIFY2(!profile.valid(), python);
        }
        profile = host();
        profile.kind = je::RemoteHost::Kind::Docker;
        for (const auto& name : {"-it", "/bin/app", "app:1", "app@", "a;hostname", "api container", "repo/app"}) {
            profile.address = name;
            QVERIFY2(!profile.valid(), name);
        }
        profile = host();
        profile.port = 0;
        QVERIFY(!profile.valid());
        profile.port = 65536;
        QVERIFY(!profile.valid());
    }

    void refusesAmbiguousFileMappingsAndPrivateFolders() {
        const auto good = host();
        for (const auto& root : {"", "/", "//server/project", "relative", "~/app", "/app/../etc",
                                 "/app/.", "/app/", "/app\\src", "/a\nb"}) {
            auto bad = good;
            bad.root = root;
            QVERIFY2(!bad.valid(), root);
        }
        for (const auto& path : {"", "/etc/passwd", "\\etc", "a\\b", "a//b", "a/", "a/..", "a/./file.py",
                                 "folder.txt:pipe", "CON", "aux.txt", "LPT1", "Nul.csv", "file.", "trailing ",
                                 "src/.env", ".git/config", ".ssh/id_rsa", "../other", "file\nname"}) {
            QVERIFY2(!je::remoteRelativePathAllowed(path), path);
            QVERIFY2(good.localPath(good.root + '/' + path).isEmpty(), path);
        }
        QVERIFY(good.relativeFile(project_.path() + "-backup/run.py").isEmpty());
        QVERIFY(good.relativeFile(project_.filePath("src/../run.py")).isEmpty());
        QVERIFY(good.localPath(good.root + "-backup/run.py").isEmpty());
        QVERIFY(good.localPath(good.root.toUpper() + "/run.py").isEmpty());
    }

    void refusesLocalLinksEvenIfTheTargetIsAFile() {
        const auto profile = host();
        QFile file(settings_.filePath("outside.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        const auto link = project_.filePath("inside.lnk");
        QVERIFY(file.link(link));
        QVERIFY(profile.checkedFile("inside.lnk").isEmpty());
    }

    void mapsUnicodeAndPunctuationWithoutCanonicalisingThroughLinks() {
        const auto good = host();
        const QString path = QStringLiteral("src/你好 '$(date).py");
        const QString local = project_.filePath(path);
        QCOMPARE(good.relativeFile(local), path);
        QCOMPARE(good.localPath(good.root + '/' + path), local);
        QCOMPARE(good.localPath(path), local);
        QVERIFY(good.checkedFile(path).isEmpty());
        QVERIFY(QDir(project_.path()).mkpath("src"));
        QCOMPARE(good.checkedFile(path), local);
        QFile file(local);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        QCOMPARE(good.checkedFile(path), local);
        QVERIFY(good.checkedFile("src").isEmpty());
        QVERIFY(good.checkedFile("../other.txt").isEmpty());
        QVERIFY(good.checkedFile(".env").isEmpty());
    }

    void raspberryPiDefaultsFollowTheUserAndAvoidTakenNames() {
        const auto pi = je::raspberryPiProfile(project_.path(), {});
        QVERIFY(pi.valid());
        QCOMPARE(pi.kind, je::RemoteHost::Kind::Ssh);
        QCOMPARE(pi.address, QString("pi@raspberrypi.local"));
        QCOMPARE(pi.port, je::RemoteHost::kDefaultPort);
        QCOMPARE(pi.python, QString("python3"));
        const auto name = QFileInfo(project_.path()).fileName();
        QCOMPARE(pi.root, "/home/pi/" + name);
        const QStringList taken{"Raspberry Pi", "Raspberry Pi 2"};
        QCOMPARE(je::raspberryPiProfile(project_.path(), taken).name, QString("Raspberry Pi 3"));
        QCOMPARE(je::defaultRemoteFolder("maker@pi5.local", project_.path()), "/home/maker/" + name);
        QCOMPARE(je::defaultRemoteFolder("root@pi5.local", project_.path()), "/root/" + name);
        QCOMPARE(je::defaultRemoteFolder("-bad@pi5.local", "C:/work/.hidden"), QString("/home/pi/project"));
    }

private:
    je::RemoteHost host() const {
        je::RemoteHost profile;
        profile.project = project_.path();
        profile.name = "Build";
        profile.address = "user@work.example";
        profile.root = "/srv/My Project";
        profile.python = "/opt/venv/bin/python3.12";
        return profile;
    }

    QTemporaryDir settings_;
    QTemporaryDir project_;
};

QTEST_GUILESS_MAIN(TestRemoteHost)
#include "test_remote_host.moc"
