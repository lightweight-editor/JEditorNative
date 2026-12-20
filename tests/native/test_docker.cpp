#include "core/DockerContainers.h"
#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "ui/DockerPanel.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTabWidget>
#include <QPlainTextEdit>
#include <QProcessEnvironment>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

namespace {

const QString kRunningId = QString(64, u'a');
const QString kExitedId = QString(64, u'b');

// 替身 docker：ps 回兩個容器，logs 回一行，stop 成功，其他動作失敗
// A stand-in docker: ps lists two containers, logs prints a line, stop succeeds and other actions fail.
const char* const kFakeDocker =
    "import json, sys\n"
    "args = sys.argv[1:]\n"
    "if args[0] == 'ps':\n"
    "    print(json.dumps({'ID': 'a' * 64, 'Names': 'web', 'Image': 'nginx', 'State': 'running', 'Status': 'Up 2 minutes', 'Ports': '80/tcp', 'Labels': 'com.docker.compose.project=shop,tier=front'}))\n"
    "    print(json.dumps({'ID': 'b' * 64, 'Names': 'db', 'Image': 'postgres', 'State': 'exited', 'Status': 'Exited (0)', 'Ports': '', 'Labels': ''}))\n"
    "elif args[0] == 'images':\n"
    "    print(json.dumps({'ID': 'sha256:' + 'c' * 64, 'Repository': 'nginx', 'Tag': 'latest', 'CreatedSince': '2 days ago', 'Size': '180MB'}))\n"
    "    print(json.dumps({'ID': 'sha256:' + 'd' * 64, 'Repository': '<none>', 'Tag': '<none>', 'CreatedSince': '3 weeks ago', 'Size': '1MB'}))\n"
    "elif args[:2] == ['volume', 'ls']:\n"
    "    print(json.dumps({'Name': 'pgdata', 'Driver': 'local', 'Scope': 'local'}))\n"
    "elif args[:2] == ['network', 'ls']:\n"
    "    print(json.dumps({'ID': 'e' * 64, 'Name': 'bridge', 'Driver': 'bridge', 'Scope': 'local'}))\n"
    "    print(json.dumps({'ID': 'f' * 64, 'Name': 'shop_default', 'Driver': 'bridge', 'Scope': 'local'}))\n"
    "elif args[0] in ('volume', 'network') and args[1] == 'rm':\n"
    "    print(args[2])\n"
    "elif args[0] == 'logs':\n"
    "    print('hello from ' + args[-1][:4])\n"
    "elif args[0] in ('stop', 'rmi'):\n"
    "    print(args[1])\n"
    "elif args[0] == 'compose' and args[1] == '-f':\n"
    "    print('stack ' + args[3])\n"
    "elif args[0] == 'compose' and args[1:3] == ['-p', 'shop']:\n"
    "    print('compose ' + args[3])\n"
    "else:\n"
    "    sys.stderr.write('refused by stand-in\\n')\n"
    "    sys.exit(1)\n";

// podman ps -a --format json 的真實樣子：一個陣列，Names 是陣列、Labels 與 Ports 是物件或 null、時間是紀元秒數。
// What podman ps -a --format json really prints: one array, Names an array, Labels and Ports objects or
// null, times in epoch seconds.
const char* const kPodmanPs = R"j([
  {
    "AutoRemove": false,
    "Command": ["nginx", "-g", "daemon off;"],
    "Created": 1700000000,
    "CreatedAt": "2 minutes ago",
    "Exited": false,
    "ExitedAt": -62135596800,
    "ExitCode": 0,
    "Id": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
    "Image": "docker.io/library/nginx:latest",
    "ImageID": "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc",
    "IsInfra": false,
    "Labels": {"com.docker.compose.project": "shop", "io.podman.compose.project": "shop"},
    "Mounts": [],
    "Names": ["web"],
    "Namespaces": {},
    "Networks": ["shop_default"],
    "Pid": 4242,
    "Pod": "",
    "PodName": "",
    "Ports": [{"host_ip": "", "container_port": 80, "host_port": 8080, "range": 1, "protocol": "tcp"},
              {"host_ip": "127.0.0.1", "container_port": 5000, "host_port": 5000, "range": 2, "protocol": "udp"}],
    "Size": null,
    "StartedAt": 1700000005,
    "State": "running",
    "Status": "Up 2 minutes"
  },
  {
    "Id": "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
    "Image": "docker.io/library/postgres:16",
    "Labels": null,
    "Names": ["db"],
    "Ports": null,
    "State": "exited"
  }
]
)j";

// podman images --format json：每筆一個映像，RepoTags 可有多個，懸置映像為 null；大小是位元組數。
// podman images --format json: one entry per image, several RepoTags or null when dangling; sizes in bytes.
const char* const kPodmanImages = R"j([
  {"Id": "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc", "ParentId": "",
   "RepoTags": ["docker.io/library/nginx:latest", "localhost:5000/nginx:1.25"],
   "RepoDigests": ["docker.io/library/nginx@sha256:dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"],
   "Size": 187000000, "SharedSize": 0, "VirtualSize": 187000000, "Labels": {"maintainer": "NGINX"},
   "Containers": 1, "Names": ["docker.io/library/nginx:latest", "localhost:5000/nginx:1.25"],
   "Digest": "sha256:dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd",
   "History": [], "Created": 1700000000, "CreatedAt": "2023-11-14T22:13:20Z"},
  {"Id": "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee", "RepoTags": null,
   "Size": 1200, "Created": 1690000000, "Dangling": true}
]
)j";

// 替身 podman：只接受 --format json，其餘和替身 docker 相同的子命令
// A stand-in podman: it accepts only --format json and otherwise the same subcommands as the docker stand-in.
const char* const kFakePodman =
    "import json, sys\n"
    "args = sys.argv[1:]\n"
    "if args[0] == 'ps' and args[-2:] == ['--format', 'json']:\n"
    "    print(json.dumps([{'Id': 'a' * 64, 'Names': ['web'], 'Image': 'nginx', 'State': 'running', 'Status': 'Up 2 minutes',\n"
    "                       'Ports': [{'host_ip': '', 'container_port': 80, 'host_port': 8080, 'range': 1, 'protocol': 'tcp'}],\n"
    "                       'Labels': {'com.docker.compose.project': 'shop'}, 'Created': 1700000000}], indent=2))\n"
    "elif args[0] == 'images' and args[-1] == 'json':\n"
    "    print(json.dumps([{'Id': 'c' * 64, 'RepoTags': ['docker.io/library/nginx:latest'], 'Size': 1000, 'Created': 1700000000}], indent=2))\n"
    "elif args[:2] == ['volume', 'ls'] and args[-1] == 'json':\n"
    "    print(json.dumps([{'Name': 'pgdata', 'Driver': 'local', 'Scope': 'local'}]))\n"
    "elif args[:2] == ['network', 'ls'] and args[-1] == 'json':\n"
    "    print(json.dumps([{'name': 'podman', 'id': 'e' * 64, 'driver': 'bridge'}, {'name': 'shop_default', 'id': 'f' * 64, 'driver': 'bridge'}]))\n"
    "elif args[0] in ('stop', 'rmi'):\n"
    "    print(args[1])\n"
    "else:\n"
    "    sys.stderr.write('refused by stand-in\\n')\n"
    "    sys.exit(1)\n";

QToolButton* button(QWidget& panel, const QString& text) {
    for (auto* candidate : panel.findChildren<QToolButton*>()) {
        if (candidate->text() == text) {
            return candidate;
        }
    }
    return nullptr;
}

}  // namespace

class TestDocker : public QObject {
    Q_OBJECT

private slots:
    // 引擎選擇存在共用的測試設定檔，每個測試都從自動開始 / The engine choice lives in the shared test settings, so each test starts from automatic.
    void init() { je::openSettings()->remove(QLatin1String(je::kContainerEngineKey)); }

    void parsesPsJsonAndRejectsAnythingElse() {
        const QByteArray output = "{\"ID\":\"" + kRunningId.toUtf8()
                                  + "\",\"Names\":\"web\",\"Image\":\"nginx\",\"State\":\"running\",\"Status\":\"Up\",\"Ports\":\"80/tcp\"}\n"
                                    "{\"ID\":\"" + kExitedId.toUtf8()
                                  + "\",\"Names\":\"old\",\"Image\":\"busybox\",\"Status\":\"Up 3 hours\"}\n\n";
        const auto containers = je::parseDockerContainers(output);
        QVERIFY(containers);
        QCOMPARE(containers->size(), 2);
        QVERIFY(containers->at(0).running());
        QCOMPARE(containers->at(0).ports, QString("80/tcp"));
        QCOMPARE(containers->at(1).state, QString("running"));
        QVERIFY(je::parseDockerContainers("").has_value());
        const QByteArray id = kRunningId.toUtf8();
        const QList<QByteArray> invalid{
            "not json",
            "[1]",
            "[{\"Id\":\"" + kRunningId.toUtf8() + "\"",
            "{\"ID\":\"--rm\",\"Names\":\"x\",\"Image\":\"i\",\"Status\":\"Up\"}",
            "{\"ID\":\"" + id + "\",\"Names\":1,\"Image\":\"i\",\"Status\":\"Up\"}",
            "{\"ID\":\"" + id + "\",\"Image\":\"i\",\"Status\":\"Up\"}",
        };
        for (const QByteArray& bad : invalid) {
            QVERIFY2(!je::parseDockerContainers(bad), bad.constData());
        }
    }

    void composeLabelsAndImagesAreReadStrictly() {
        const QByteArray id = kRunningId.toUtf8();
        const auto grouped = je::parseDockerContainers("{\"ID\":\"" + id + "\",\"Names\":\"w\",\"Image\":\"i\",\"Status\":\"Up\","
                                                       "\"Labels\":\"a=b,com.docker.compose.project=shop\"}");
        QVERIFY(grouped);
        QCOMPARE(grouped->first().compose, QString("shop"));
        const auto unsafe = je::parseDockerContainers("{\"ID\":\"" + id + "\",\"Names\":\"w\",\"Image\":\"i\",\"Status\":\"Up\","
                                                      "\"Labels\":\"com.docker.compose.project=-p\"}");
        QVERIFY(unsafe && unsafe->first().compose.isEmpty());
        QCOMPARE(je::dockerComposeArguments(je::DockerAction::Restart, "shop"), QStringList({"compose", "-p", "shop", "restart"}));
        for (const QString& project : QStringList{"-p", "Shop", "", "a b", QString(64, u'a')}) {
            QVERIFY2(je::dockerComposeArguments(je::DockerAction::Stop, project).isEmpty(), qPrintable(project));
        }
        const QByteArray image = "{\"ID\":\"sha256:" + QByteArray(64, 'e') + "\",\"Repository\":\"r\",\"Tag\":\"t\"}";
        const auto images = je::parseDockerImages(image);
        QVERIFY(images && images->size() == 1);
        QCOMPARE(je::dockerRemoveImageArguments(images->first().id), QStringList({"rmi", "sha256:" + QString(64, u'e')}));
        QVERIFY(!je::parseDockerImages("{\"ID\":\"--force\",\"Repository\":\"r\",\"Tag\":\"t\"}"));
        QVERIFY(je::dockerRemoveImageArguments("eeeeeeeeeeee").isEmpty());
        const auto volumes = je::parseDockerVolumes("{\"Name\":\"data.v1\",\"Driver\":\"local\",\"Scope\":\"local\"}");
        QVERIFY(volumes && volumes->first().name == "data.v1");
        QVERIFY(!je::parseDockerVolumes("{\"Name\":\"-f\",\"Driver\":\"local\"}"));
        QCOMPARE(je::dockerRemoveVolumeArguments("data.v1"), QStringList({"volume", "rm", "data.v1"}));
        const auto networks = je::parseDockerNetworks("{\"ID\":\"" + QByteArray(64, 'f') + "\",\"Name\":\"host\",\"Driver\":\"host\"}");
        QVERIFY(networks && je::builtInDockerNetwork(networks->first().name));
        QVERIFY(je::dockerRemoveNetworkArguments("host").isEmpty());
    }

    void actionArgumentsNeverCarryAnOption() {
        QCOMPARE(je::dockerActionArguments(je::DockerAction::Stop, kRunningId), QStringList({"stop", kRunningId}));
        QCOMPARE(je::dockerActionArguments(je::DockerAction::Logs, kRunningId).last(), kRunningId);
        for (const QString& id : QStringList{"--help", "ABCDEF123456", "abc", QString(65, u'a'), "aaaaaaaaaaaa aaaa"}) {
            QVERIFY2(je::dockerActionArguments(je::DockerAction::Start, id).isEmpty(), qPrintable(id));
        }
        QVERIFY(je::validDockerId("0123456789ab"));
    }

    void trustedClientSkipsRelativeAndProjectEntries() {
        QTemporaryDir project;
        QTemporaryDir tools;
        const QString name = "fakeclient";
#ifdef Q_OS_WIN
        const QString file = name + ".exe";
#else
        const QString file = name;
#endif
        for (const QString& dir : {project.filePath("bin"), tools.path()}) {
            QDir().mkpath(dir);
            QFile client(QDir(dir).filePath(file));
            QVERIFY(client.open(QIODevice::WriteOnly));
            client.setPermissions(client.permissions() | QFile::ExeOwner);
        }
        QProcessEnvironment environment;
        const auto separator = QDir::listSeparator();
        environment.insert("PATH", QStringList{"bin", project.filePath("bin"), tools.path()}.join(separator));
        const QString found = je::trustedClient(name, environment, project.path());
        QCOMPARE(QFileInfo(found).canonicalPath(), QFileInfo(tools.path()).canonicalFilePath());
        environment.insert("PATH", project.filePath("bin"));
        QVERIFY(je::trustedClient(name, environment, project.path()).isEmpty());
        QVERIFY(!je::trustedClient(name, environment, QString()).isEmpty());
    }

    void panelGroupsComposeProjectsAndRunsActions() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        je::DockerPanel panel({}, {python, "-c", kFakeDocker});
        QSignalSpy messages(&panel, &je::DockerPanel::message);
        panel.show();
        auto* list = panel.findChild<QTreeWidget*>("dockerContainers");
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 2, 15000);
        auto* project = list->topLevelItem(0);
        QCOMPARE(project->text(0), QString("shop"));
        QCOMPARE(project->childCount(), 1);
        QCOMPARE(project->text(2), QString("1 of 1 running"));
        list->setCurrentItem(project->child(0));
        QTRY_VERIFY(button(panel, "Stop")->isEnabled());
        QVERIFY(!button(panel, "Start")->isEnabled());
        button(panel, "Logs")->click();
        auto* logs = panel.findChild<QPlainTextEdit*>();
        QTRY_VERIFY_WITH_TIMEOUT(logs->toPlainText().contains("hello from aaaa"), 15000);
        QTRY_VERIFY(button(panel, "Stop")->isEnabled());
        button(panel, "Stop")->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 1, 15000);
        QCOMPARE(messages.at(0).at(0).toString(), QString("Stopped web"));
        // 重新整理（容器再映像）結束後，選取會回到仍在執行的 web / After the refresh, containers then images, web is selected again.
        QTRY_VERIFY_WITH_TIMEOUT(button(panel, "Stop")->isEnabled(), 15000);
        list->setCurrentItem(list->topLevelItem(0));
        QVERIFY(button(panel, "Start")->isEnabled());
        button(panel, "Start")->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 2, 15000);
        QCOMPARE(messages.at(1).at(0).toString(), QString("Started shop"));
        QTRY_VERIFY_WITH_TIMEOUT(button(panel, "Start")->isEnabled(), 15000);
        list->setCurrentItem(list->topLevelItem(1));
        button(panel, "Start")->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 3, 15000);
        QVERIFY(messages.at(2).at(0).toString().contains("refused by stand-in"));
    }

    void imagesAreListedAndRemovedAfterConfirmation() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        je::DockerPanel panel({}, {python, "-c", kFakeDocker});
        QSignalSpy messages(&panel, &je::DockerPanel::message);
        panel.show();
        panel.findChild<QTabWidget*>()->setCurrentIndex(1);
        auto* images = panel.findChild<QTreeWidget*>("dockerImages");
        QTRY_COMPARE_WITH_TIMEOUT(images->topLevelItemCount(), 2, 15000);
        QCOMPARE(images->topLevelItem(0)->text(2), QString(12, u'c'));
        QTRY_VERIFY(button(panel, "Remove")->isEnabled());
        button(panel, "Remove")->click();
        QTRY_VERIFY(panel.findChild<QMessageBox*>());
        auto* box = panel.findChild<QMessageBox*>();
        QVERIFY(box->text().contains("nginx:latest"));
        box->button(QMessageBox::Yes)->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 1, 15000);
        QCOMPARE(messages.at(0).at(0).toString(), QString("Removed nginx:latest"));
    }

    void volumesAndNetworksAreListedAndBuiltInNetworksKept() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        je::DockerPanel panel({}, {python, "-c", kFakeDocker});
        QSignalSpy messages(&panel, &je::DockerPanel::message);
        panel.show();
        auto* label = panel.findChild<QLabel*>();
        QTRY_VERIFY_WITH_TIMEOUT(label->text().contains("2 network(s)"), 15000);
        QVERIFY(label->text().contains("1 volume(s)"));
        auto* pages = panel.findChild<QTabWidget*>();
        auto* networks = panel.findChild<QTreeWidget*>("dockerNetworks");
        pages->setCurrentIndex(3);
        QCOMPARE(networks->currentItem()->text(0), QString("bridge"));
        QVERIFY(!button(panel, "Remove")->isEnabled());
        networks->setCurrentItem(networks->topLevelItem(1));
        QVERIFY(button(panel, "Remove")->isEnabled());
        pages->setCurrentIndex(2);
        button(panel, "Remove")->click();
        QTRY_VERIFY(panel.findChild<QMessageBox*>());
        panel.findChild<QMessageBox*>()->button(QMessageBox::Yes)->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 1, 15000);
        QCOMPARE(messages.at(0).at(0).toString(), QString("Removed pgdata"));
    }

    void composeFileIsFoundAndPassedAsAnAbsolutePath() {
        QTemporaryDir project;
        QVERIFY(je::findComposeFile(project.path()).isEmpty());
        QFile legacy(project.filePath("docker-compose.yml"));
        QVERIFY(legacy.open(QIODevice::WriteOnly));
        legacy.close();
        QCOMPARE(QFileInfo(je::findComposeFile(project.path())).fileName(), QString("docker-compose.yml"));
        QFile preferred(project.filePath("compose.yaml"));
        QVERIFY(preferred.open(QIODevice::WriteOnly));
        preferred.close();
        const QString file = je::findComposeFile(project.path());
        QCOMPARE(QFileInfo(file).fileName(), QString("compose.yaml"));
        QCOMPARE(je::dockerComposeFileArguments(file, true).mid(3), QStringList({"up", "-d"}));
        QCOMPARE(je::dockerComposeFileArguments(file, false).last(), QString("down"));
        QVERIFY(je::dockerComposeFileArguments("compose.yaml", true).isEmpty());
        QVERIFY(je::dockerComposeFileArguments(project.filePath("run.sh"), true).isEmpty());
    }

    void composeUpAndDownRunOnTheProjectFile() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir project;
        QFile file(project.filePath("compose.yaml"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("services: {}\n");
        file.close();
        je::DockerPanel panel(project.path(), {python, "-c", kFakeDocker});
        QSignalSpy messages(&panel, &je::DockerPanel::message);
        panel.show();
        QTRY_VERIFY_WITH_TIMEOUT(button(panel, "Compose Up")->isEnabled(), 15000);
        button(panel, "Compose Up")->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 1, 15000);
        QCOMPARE(messages.at(0).at(0).toString(), QString("The Compose stack is up"));
        QTRY_VERIFY(panel.findChild<QPlainTextEdit*>()->toPlainText().contains("stack up"));
        QTRY_VERIFY_WITH_TIMEOUT(button(panel, "Compose Down")->isEnabled(), 15000);
        button(panel, "Compose Down")->click();
        QTRY_VERIFY(panel.findChild<QMessageBox*>());
        panel.findChild<QMessageBox*>()->button(QMessageBox::Yes)->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 2, 15000);
        QCOMPARE(messages.at(1).at(0).toString(), QString("The Compose stack is down"));
    }

    // 對真的 Docker 守護程式跑一次；只有設定 JEDITOR_TEST_DOCKER=1 才執行，會下載 busybox
    // One run against a real Docker daemon. It needs JEDITOR_TEST_DOCKER=1 and pulls busybox.
    void realDockerComposeRoundTrip() {
        if (qEnvironmentVariable("JEDITOR_TEST_DOCKER") != "1") {
            QSKIP("Set JEDITOR_TEST_DOCKER=1 to run against the local Docker daemon.");
        }
        QTemporaryDir project;
        QFile file(project.filePath("compose.yaml"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("name: jeditor-docker-test\nservices:\n  probe:\n    image: busybox\n    command: sleep 300\n");
        file.close();
        je::DockerPanel panel(QDir::cleanPath(project.path()));
        QSignalSpy messages(&panel, &je::DockerPanel::message);
        panel.show();
        QTRY_VERIFY_WITH_TIMEOUT(button(panel, "Compose Up")->isEnabled(), 60000);
        button(panel, "Compose Up")->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 1, 300000);
        QCOMPARE(messages.at(0).at(0).toString(), QString("The Compose stack is up"));
        auto* list = panel.findChild<QTreeWidget*>("dockerContainers");
        const auto stack = [list]() -> QTreeWidgetItem* {
            for (int i = 0; i < list->topLevelItemCount(); ++i) {
                if (list->topLevelItem(i)->text(0) == "jeditor-docker-test") {
                    return list->topLevelItem(i);
                }
            }
            return nullptr;
        };
        QTRY_VERIFY_WITH_TIMEOUT(stack() && stack()->childCount() == 1 && button(panel, "Refresh")->isEnabled(), 60000);
        QCOMPARE(stack()->child(0)->text(2), QString("running"));
        QTRY_VERIFY_WITH_TIMEOUT(button(panel, "Stop")->isEnabled() || button(panel, "Start")->isEnabled(), 60000);
        list->setCurrentItem(stack());
        QTRY_VERIFY_WITH_TIMEOUT(button(panel, "Stop")->isEnabled(), 60000);
        button(panel, "Stop")->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 2, 120000);
        QCOMPARE(messages.at(1).at(0).toString(), QString("Stopped jeditor-docker-test"));
        auto* images = panel.findChild<QTreeWidget*>("dockerImages");
        QTRY_VERIFY_WITH_TIMEOUT(!images->findItems("busybox", Qt::MatchExactly).isEmpty(), 60000);
        QTRY_VERIFY_WITH_TIMEOUT(button(panel, "Compose Down")->isEnabled(), 60000);
        button(panel, "Compose Down")->click();
        QTRY_VERIFY(panel.findChild<QMessageBox*>());
        panel.findChild<QMessageBox*>()->button(QMessageBox::Yes)->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 3, 120000);
        QCOMPARE(messages.at(2).at(0).toString(), QString("The Compose stack is down"));
        QTRY_VERIFY_WITH_TIMEOUT(!stack() && button(panel, "Refresh")->isEnabled(), 60000);
    }

    void podmanArraysAreParsedWithTheirOwnFieldNames() {
        const auto containers = je::parseDockerContainers(kPodmanPs);
        QVERIFY(containers);
        QCOMPARE(containers->size(), 2);
        const je::DockerContainer& web = containers->at(0);
        QCOMPARE(web.id, kRunningId);
        QCOMPARE(web.name, QString("web"));
        QCOMPARE(web.image, QString("docker.io/library/nginx:latest"));
        QVERIFY(web.running());
        QCOMPARE(web.status, QString("Up 2 minutes"));
        QCOMPARE(web.ports, QString("8080->80/tcp, 127.0.0.1:5000-5001->5000-5001/udp"));
        QCOMPARE(web.compose, QString("shop"));
        const je::DockerContainer& db = containers->at(1);
        QVERIFY(!db.running());
        QCOMPARE(db.status, QString("exited"));
        QVERIFY(db.ports.isEmpty() && db.compose.isEmpty());
        QVERIFY(je::parseDockerContainers("[]").has_value());
        QVERIFY(je::parseDockerContainers("[]")->isEmpty());
        const QByteArray id = kRunningId.toUtf8();
        const QList<QByteArray> invalid{
            "[{\"Id\":\"" + id + "\",\"Names\":[],\"Image\":\"i\",\"State\":\"running\"}]",
            "[{\"Id\":\"" + id + "\",\"Names\":[\"w\"],\"Image\":\"i\"}]",
            "[{\"Id\":\"" + id + "\",\"Names\":[\"w\"],\"Image\":\"i\",\"State\":\"running\",\"Ports\":[1]}]",
            "[{\"Id\":\"--all\",\"Names\":[\"w\"],\"Image\":\"i\",\"State\":\"running\"}]",
        };
        for (const QByteArray& bad : invalid) {
            QVERIFY2(!je::parseDockerContainers(bad), bad.constData());
        }
    }

    void podmanImagesVolumesAndNetworksAreRead() {
        const auto images = je::parseDockerImages(kPodmanImages);
        QVERIFY(images);
        QCOMPARE(images->size(), 3);
        const QString nginx = "sha256:" + QString(64, u'c');
        QCOMPARE(images->at(0).id, nginx);
        QCOMPARE(images->at(0).repository, QString("docker.io/library/nginx"));
        QCOMPARE(images->at(0).tag, QString("latest"));
        QCOMPARE(images->at(1).repository, QString("localhost:5000/nginx"));
        QCOMPARE(images->at(1).tag, QString("1.25"));
        QVERIFY(images->at(0).size.contains("MB"));
        QVERIFY(images->at(0).created.startsWith("2023-11-1"));
        QCOMPARE(images->at(2).repository, QString("<none>"));
        QCOMPARE(images->at(2).tag, QString("<none>"));
        QCOMPARE(je::dockerRemoveImageArguments(nginx, je::ContainerEngine::Podman), QStringList({"rmi", QString(64, u'c')}));
        QCOMPARE(je::dockerRemoveImageArguments(nginx), QStringList({"rmi", nginx}));
        QVERIFY(!je::parseDockerImages("[{\"Id\":\"cafe\",\"RepoTags\":null}]"));
        const auto volumes = je::parseDockerVolumes(
            R"j([{"Name": "pgdata", "Driver": "local", "Mountpoint": "/var/lib/containers/storage/volumes/pgdata/_data",
                  "CreatedAt": "2023-11-14T22:13:20Z", "Labels": {}, "Scope": "local", "Options": {}, "MountCount": 0}])j");
        QVERIFY(volumes && volumes->size() == 1 && volumes->first().name == "pgdata");
        const auto networks = je::parseDockerNetworks(
            R"j([{"name": "podman", "id": "2f259bab93aaaaa2542ba43ef33eb990d0999ee1b9924b557b7be53c0b7a1bb9", "driver": "bridge",
                  "network_interface": "podman0", "created": "2023-11-14T22:13:20Z", "subnets": [{"subnet": "10.88.0.0/16"}],
                  "ipv6_enabled": false, "internal": false, "dns_enabled": false},
                 {"name": "legacy", "driver": "bridge"}])j");
        QVERIFY(networks && networks->size() == 2);
        QCOMPARE(networks->at(0).driver, QString("bridge"));
        QVERIFY(je::builtInDockerNetwork(networks->at(0).name, je::ContainerEngine::Podman));
        QVERIFY(!je::builtInDockerNetwork(networks->at(0).name));
        QVERIFY(networks->at(1).id.isEmpty());
        const QByteArray optionId = R"j([{"name": "x", "id": "--force"}])j";
        QVERIFY(!je::parseDockerNetworks(optionId));
    }

    void engineChoiceSelectsProgramsAndFormats() {
        using je::ContainerEngine;
        for (const ContainerEngine engine : {ContainerEngine::Automatic, ContainerEngine::Docker, ContainerEngine::Podman}) {
            QCOMPARE(je::containerEngineFromKey(je::containerEngineKey(engine)), engine);
        }
        QCOMPARE(je::containerEngineFromKey("something else"), ContainerEngine::Automatic);
        QCOMPARE(je::containerEnginePrograms(ContainerEngine::Automatic), QStringList({"docker", "podman"}));
        QCOMPARE(je::containerEnginePrograms(ContainerEngine::Podman), QStringList({"podman"}));
        QCOMPARE(je::containerEngineForProgram("C:/Program Files/RedHat/Podman/podman.exe"), ContainerEngine::Podman);
        QCOMPARE(je::containerEngineForProgram("/usr/bin/docker"), ContainerEngine::Docker);
        QCOMPARE(je::dockerListArguments(ContainerEngine::Podman).mid(0, 1), QStringList({"ps"}));
        QCOMPARE(je::dockerListArguments(ContainerEngine::Podman).last(), QString("json"));
        QCOMPARE(je::dockerListArguments().last(), QString("{{json .}}"));
        QCOMPARE(je::dockerImageListArguments(ContainerEngine::Podman).last(), QString("json"));
        QCOMPARE(je::dockerVolumeListArguments(ContainerEngine::Podman), QStringList({"volume", "ls", "--format", "json"}));
        QCOMPARE(je::dockerNetworkListArguments(ContainerEngine::Podman).last(), QString("json"));
    }

    void podmanEngineIsChosenInTheToolbar() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        je::DockerPanel panel({}, {python, "-c", kFakePodman});
        QSignalSpy messages(&panel, &je::DockerPanel::message);
        auto* engine = panel.findChild<QComboBox*>("dockerEngine");
        QCOMPARE(engine->currentIndex(), 0);
        engine->setCurrentIndex(engine->findText("Podman"));
        QCOMPARE(je::openSettings()->value(QLatin1String(je::kContainerEngineKey)).toString(), QString("podman"));
        panel.show();
        auto* list = panel.findChild<QTreeWidget*>("dockerContainers");
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 1, 15000);
        QCOMPARE(list->topLevelItem(0)->text(0), QString("shop"));
        QCOMPARE(list->topLevelItem(0)->child(0)->text(4), QString("8080->80/tcp"));
        auto* label = panel.findChild<QLabel*>();
        QTRY_VERIFY_WITH_TIMEOUT(label->text().contains("2 network(s)"), 15000);
        auto* pages = panel.findChild<QTabWidget*>();
        pages->setCurrentIndex(3);
        QVERIFY(!button(panel, "Remove")->isEnabled());
        pages->setCurrentIndex(1);
        QTRY_VERIFY(button(panel, "Remove")->isEnabled());
        button(panel, "Remove")->click();
        QTRY_VERIFY(panel.findChild<QMessageBox*>());
        panel.findChild<QMessageBox*>()->button(QMessageBox::Yes)->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 1, 15000);
        QCOMPARE(messages.at(0).at(0).toString(), QString("Removed docker.io/library/nginx:latest"));
    }

    // 用 Podman 時錯誤訊息寫 Podman，不寫 Docker / With Podman in use, errors name Podman rather than Docker.
    void podmanErrorsNameTheEngineInUse() {
        QCOMPARE(je::containerEngineDisplayName(je::ContainerEngine::Podman), QString("Podman"));
        QCOMPARE(je::containerEngineDisplayName(je::ContainerEngine::Docker), QString("Docker"));
        QCOMPARE(je::containerEngineDisplayName(je::ContainerEngine::Automatic), QString("Docker"));
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        je::DockerPanel panel({}, {python, "-c", kFakePodman});
        QSignalSpy messages(&panel, &je::DockerPanel::message);
        auto* engine = panel.findChild<QComboBox*>("dockerEngine");
        engine->setCurrentIndex(engine->findText("Podman"));
        panel.show();
        auto* list = panel.findChild<QTreeWidget*>("dockerContainers");
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 1, 15000);
        list->setCurrentItem(list->topLevelItem(0)->child(0));
        QTRY_VERIFY_WITH_TIMEOUT(button(panel, "Restart")->isEnabled(), 15000);
        button(panel, "Restart")->click();
        QTRY_COMPARE_WITH_TIMEOUT(messages.size(), 1, 15000);
        const QString text = messages.at(0).at(0).toString();
        QVERIFY2(text.startsWith("Podman could not change web"), qPrintable(text));
    }

    void missingDockerIsReported() {
        je::DockerPanel panel({}, {QDir::temp().filePath("no-such-docker-program.exe")});
        panel.show();
        auto* list = panel.findChild<QTreeWidget*>("dockerContainers");
        QTRY_VERIFY(panel.findChild<QLabel*>()->text().contains("did not answer"));
        QCOMPARE(list->topLevelItemCount(), 0);
    }
};

QTEST_MAIN(TestDocker)
#include "test_docker.moc"
