// Dev Container：設定檔的解析、交給 Docker 的參數，以及從視窗開啟、執行到停止的流程。
// Dev Containers: parsing the configuration, the arguments given to Docker, and opening, running and stopping from the window.

#include "core/DevContainer.h"
#include "core/LspTypes.h"
#include "core/RemoteJobs.h"
#include "core/Settings.h"
#include "ui/ConsoleOutput.h"
#include "ui/DevContainerSession.h"
#include "ui/MainWindow.h"
#include "ui/RunPanel.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#endif

namespace {

constexpr char kStateVariable[] = "JEDITOR_FAKE_DOCKER";
constexpr char kContainerId[] = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

bool writeFile(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

QByteArray bytesOf(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// 替身 docker：把狀態放在一個資料夾，只認得編輯器會用的指令。environment 檔記下以名稱傳遞的變數值。
// A stand-in docker that keeps its state in a folder and knows only the commands the editor uses. The environment file
// records the values of variables that were passed by name.
class FakeDocker {
public:
    explicit FakeDocker(QStringList arguments) : folder_(qEnvironmentVariable(kStateVariable)), arguments_(std::move(arguments)) {
        if (arguments_.value(0) == "--context") {
            arguments_ = arguments_.mid(2);
        }
        QFile log(folder_ + "/log");
        if (log.open(QIODevice::Append)) {
            log.write(QJsonDocument(QJsonArray::fromStringList(arguments_)).toJson(QJsonDocument::Compact) + '\n');
        }
    }

    int main() {
#ifdef Q_OS_WIN
        // 檔案內容要原樣送出 / File content has to go out unchanged.
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        const QString command = arguments_.value(0);
        const bool exists = QFile::exists(folder_ + "/container");
        if (command == "ps") {
            return QFile::exists(folder_ + "/down") ? 1 : print(exists ? QByteArray(kContainerId) + '\n' : QByteArray());
        }
        if (command == "build") {
            return QFile::exists(folder_ + "/broken") ? 1 : print("built\n");
        }
        if (command == "run") {
            writeFile(folder_ + "/environment", qgetenv("SECRET"));
            return writeFile(folder_ + "/container", labels()) && writeFile(folder_ + "/running", "1") ? print("started\n") : 1;
        }
        if (command == "start") {
            return writeFile(folder_ + "/running", "1") ? 0 : 1;
        }
        if (command == "stop") {
            return QFile::remove(folder_ + "/running") ? 0 : 1;
        }
        if (command == "rm") {
            QFile::remove(folder_ + "/ready");
            return QFile::remove(folder_ + "/container") && QFile::remove(folder_ + "/running") ? 0 : 1;
        }
        return command == "inspect" ? inspect() : command == "exec" ? execute() : 2;
    }

private:
    static int print(const QByteArray& text) {
        QFile output;
        return output.open(stdout, QIODevice::WriteOnly) && output.write(text) == text.size() ? 0 : 1;
    }

    QByteArray labels() const {
        QJsonObject result{{"devcontainer.metadata", R"([{"id":"x"},{"remoteUser":"vscode"}])"}};
        for (qsizetype i = 0; i + 1 < arguments_.size(); ++i) {
            if (arguments_[i] == "--label") {
                result.insert(arguments_[i + 1].section('=', 0, 0), arguments_[i + 1].section('=', 1));
            }
        }
        return QJsonDocument(result).toJson();
    }

    int inspect() const {
        const QJsonObject config{{"Labels", QJsonDocument::fromJson(bytesOf(folder_ + "/container")).object()},
                                 {"Env", QJsonArray{"PATH=/usr/bin", "EMPTY="}}};
        const QJsonObject ports{{"8000/tcp", QJsonArray{QJsonObject{{"HostIp", "127.0.0.1"}, {"HostPort", "8000"}}}}};
        return print(QJsonDocument(QJsonArray{QJsonObject{{"Id", kContainerId},
                                                          {"State", QJsonObject{{"Running", QFile::exists(folder_ + "/running")}}},
                                                          {"Config", config},
                                                          {"NetworkSettings", QJsonObject{{"Ports", ports}}}}}).toJson());
    }

    int execute() const {
        const qsizetype container = arguments_.indexOf(QLatin1String(kContainerId));
        const QStringList inside = arguments_.mid(container + 1);
        if (inside.value(0) == "cat" && inside.value(1).startsWith("/var/tmp/")) {
            return QFile::exists(folder_ + "/ready") ? 0 : 1;
        }
        if (inside.value(0) == "cat") {
            const QString path = inside.value(1);
            return path.startsWith("/workspaces/app/") ? print(bytesOf(qEnvironmentVariable("JEDITOR_FAKE_PROJECT") + path.mid(15))) : 1;
        }
        if (inside.value(0) == "touch") {
            return writeFile(folder_ + "/ready", "1") ? 0 : 1;
        }
        if (inside.value(0) == "/bin/sh") {
            return inside.value(2) == "fail" ? 1 : print("ran " + inside.value(2).toUtf8() + '\n');
        }
        return bridge(QJsonDocument::fromJson(QByteArray::fromBase64(inside.last().toLatin1())).object());
    }

    int bridge(const QJsonObject& request) const {
        const QString action = request.value("action").toString();
        if (action == "probe") {
            return print(QJsonDocument(QJsonObject{{"jeditor", 1}, {"version", "3.12.1"}, {"debugpy", true}, {"root", true}, {"server", true}})
                             .toJson(QJsonDocument::Compact) + '\n');
        }
        if (action == "exec") {
            QFile input;
            if (!input.open(stdin, QIODevice::ReadOnly | QIODevice::Unbuffered)) {
                return 1;
            }
            QByteArray spec;
            while (spec.size() < request.value("size").toInteger()) {
                spec += input.read(request.value("size").toInteger() - spec.size());
            }
            writeFile(folder_ + "/spec", spec);
            return print("inside\n");
        }
        return 1;
    }

    QString folder_;
    QStringList arguments_;
};

#ifdef Q_OS_WIN
constexpr char kProject[] = "C:/home/me/app";
#else
constexpr char kProject[] = "/home/me/app";
#endif

je::DevContainerConfig parse(const QByteArray& json, const QString& project = QLatin1String(kProject)) {
    QProcessEnvironment environment;
    environment.insert("TOKEN", "sentinel-secret");
    return je::parseDevContainer(json, project, project + "/.devcontainer/devcontainer.json", environment);
}

QString outputOf(const QWidget& window) {
    QString text;
    for (const auto* output : window.findChildren<je::ConsoleOutput*>()) {
        text += output->toPlainText();
    }
    return text;
}

QMessageBox* openBox(const QWidget& window) {
    for (auto* box : window.findChildren<QMessageBox*>()) {
        if (box->isVisible()) {
            return box;
        }
    }
    return nullptr;
}

// 失敗時說明視窗上看到什麼 / What the window shows, to explain a failure.
QString problem(const QWidget& window) {
    const auto* box = openBox(window);
    return outputOf(window) + u'\n' + (box ? box->text() : QStringLiteral("no message"));
}

}  // namespace

class TestDevContainer : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(settings_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", settings_.path().toUtf8());
        path_ = qgetenv("PATH");
        directory_ = QDir::currentPath();
    }

    void cleanup() {
        qputenv("PATH", path_);
        qunsetenv(kStateVariable);
        QDir::setCurrent(directory_);
    }

    void commentsAndTrailingCommasAreAccepted() {
        const auto json = je::strictJson("// top\n{ /* a, */ \"a\": \"// no, } \\\" /*\", \"b\": [1, 2, /* x */ ], // end\n }");
        QJsonParseError error;
        const auto object = QJsonDocument::fromJson(json, &error).object();
        QCOMPARE(error.error, QJsonParseError::NoError);
        QCOMPARE(object.value("a").toString(), QString("// no, } \" /*"));
        QCOMPARE(object.value("b").toArray().size(), 2);
        QCOMPARE(je::strictJson("{\"a\": \"unterminated"), QByteArray("{\"a\": \"unterminated"));
        QCOMPARE(je::strictJson("/* open"), QByteArray());
    }

    void readsAnImageConfiguration() {
        auto config = parse(R"j({
            "name": "Demo", "image": "python:3.12", "remoteUser": "dev", "init": true, "privileged": true,
            "containerEnv": {"SECRET": "${localEnv:TOKEN}", "HOME": "/home/dev", "WHERE": "${containerWorkspaceFolder}/data"},
            "remoteEnv": {"PATH": "${containerEnv:PATH}:/extra", "NONE": "${containerEnv:NO:fallback}"},
            "mounts": ["source=cache,target=/cache,type=volume", {"type": "bind", "source": "/a,b", "target": "/c"}],
            "forwardPorts": [8000, "db:5432"], "appPort": ["9000:9001", 8000],
            "runArgs": ["--memory", "1g"], "initializeCommand": "echo host",
            "onCreateCommand": ["pip", "install", "x"], "postCreateCommand": {"one": "a b", "two": ["c", "d"]},
            "customizations": {"vscode": {"settings": {"python.defaultInterpreterPath": "/usr/local/bin/python"}}}
        })j");
        QCOMPARE(config.error, QString());
        QCOMPARE(config.workspaceFolder, QString("/workspaces/app"));
        QCOMPARE(config.createCommands, QList<QStringList>({{"pip", "install", "x"}, {"/bin/sh", "-c", "a b"}, {"c", "d"}}));
        QProcessEnvironment environment;
        const auto arguments = je::devContainerRunArguments(config, environment);
        const auto all = arguments.join(u' ');
        // 密碼只在用戶端的環境裡；HOME 是用戶端自己要用的，所以寫在參數
        // The password is in the client's environment only; HOME belongs to the client, so it is an argument.
        QVERIFY(!all.contains("sentinel-secret"));
        QCOMPARE(environment.value("SECRET"), QString("sentinel-secret"));
        QVERIFY(all.contains("-e SECRET"));
        QVERIFY(all.contains("-e HOME=/home/dev"));
        QVERIFY(!environment.contains("HOME"));
        QCOMPARE(environment.value("WHERE"), QString("/workspaces/app/data"));
        QCOMPARE(config.hiddenValues, QStringList{"sentinel-secret"});
        QVERIFY(all.contains("--mount source=cache,target=/cache,type=volume"));
        QVERIFY(all.contains("\"source=/a,b\""));
        QVERIFY(all.contains("-p 127.0.0.1:8000:8000 -p 9000:9001"));
        QCOMPARE(arguments.count("-p"), 2);
        QVERIFY(all.contains("--init --privileged"));
        QVERIFY(all.contains("--memory 1g --entrypoint /bin/sh python:3.12 -c"));
        config.runArgs << "-e" << "PASSWORD=sentinel-secret";
        const auto summary = je::devContainerSummary(config).join(u'\n');
        QVERIFY(summary.contains("PASSWORD=•••") && !summary.contains("sentinel-secret"));
        for (const auto& part : {"python:3.12", "pip install x; a b; c d", "--privileged", "TOKEN", "echo host", "/a,b"}) {
            QVERIFY2(summary.contains(part), part);
        }
        je::DevContainerState state;
        state.id = kContainerId;
        state.environment = {{"PATH", "/usr/bin"}};
        const auto host = je::devContainerHost(config, state);
        QVERIFY(host.valid() && host.shared);
        QCOMPARE(host.user, QString("dev"));
        QCOMPARE(host.python, QString("/usr/local/bin/python"));
        QCOMPARE(host.environment.value("PATH"), QString("/usr/bin:/extra"));
        QCOMPARE(host.environment.value("NONE"), QString("fallback"));
    }

    void readsDockerfileAndComposeConfigurations() {
        auto config = parse(R"({"build": {"dockerfile": "Dockerfile", "context": "..", "target": "dev",
                                          "args": {"VERSION": "3.12"}, "cacheFrom": "base:latest"}, "overrideCommand": false})");
        QCOMPARE(config.error, QString());
        QProcessEnvironment environment;
        const auto build = je::devContainerBuildArguments(config, environment);
        QCOMPARE(QDir::fromNativeSeparators(build.at(2)), QLatin1String(kProject) + QString("/.devcontainer/Dockerfile"));
        QCOMPARE(QDir::fromNativeSeparators(build.last()), QLatin1String(kProject));
        QVERIFY(build.join(u' ').contains("--target dev --build-arg VERSION --cache-from base:latest"));
        QCOMPARE(environment.value("VERSION"), QString("3.12"));
        QCOMPARE(je::devContainerRunArguments(config, environment).last(), je::devContainerImage(config));

        config = parse(R"({"dockerComposeFile": ["../compose.yml", "extra.yml"], "service": "app", "workspaceFolder": "/work",
                           "runServices": ["db"], "containerEnv": {"SECRET": "${localEnv:TOKEN}", "PATH": "/a$b"},
                           "overrideCommand": true, "mounts": ["source=cache,target=/cache,type=volume"]})");
        QCOMPARE(config.error, QString());
        const auto up = je::devContainerComposeArguments(config, "/config/override.json", true);
        QCOMPARE(up.mid(0, 3), QStringList({"compose", "-p", "app_devcontainer_" + config.id.left(8)}));
        QCOMPARE(QDir::fromNativeSeparators(up.at(4)), QLatin1String(kProject) + QString("/compose.yml"));
        QCOMPARE(up.mid(up.indexOf("up")), QStringList({"up", "-d", "--build", "db", "app"}));
        const auto text = je::devContainerComposeOverride(config, environment);
        QVERIFY(!text.contains("sentinel-secret"));
        const auto root = QJsonDocument::fromJson(text).object();
        const auto service = root.value("services").toObject().value("app").toObject();
        QCOMPARE(service.value("environment").toArray(), QJsonArray({"PATH=/a$$b", "SECRET"}));
        QVERIFY(service.value("entrypoint").toArray().last().toString().contains("wait $$!"));
        QCOMPARE(root.value("volumes").toObject().keys(), QStringList{"cache"});
    }

    void rejectsWhatCannotWork() {
        QVERIFY(!parse("{").error.isEmpty());
        QVERIFY(!parse("{}").error.isEmpty());
        QVERIFY(!parse(R"({"image": "--privileged"})").error.isEmpty());
        QVERIFY(!parse(R"({"image": "a", "remoteUser": "-v /:/host"})").error.isEmpty());
        QVERIFY(!parse(R"({"dockerComposeFile": "c.yml", "workspaceFolder": "/w"})").error.isEmpty());
        QVERIFY(!parse(R"({"dockerComposeFile": "c.yml", "service": "app"})").error.isEmpty());
        QVERIFY(parse(R"({"image": "a", "workspaceFolder": "/a/.hidden"})").error.contains("workspaceFolder"));
        QTemporaryDir project;
        const QString file = project.filePath(".devcontainer/devcontainer.json");
        QVERIFY(writeFile(file, R"({"build": {"dockerfile": "Missing"}})"));
        const auto config = je::readDevContainer(project.path(), file, {});
        QVERIFY(config.error.contains("Missing"));
    }

    void findsConfigurationsAndNoticesChanges() {
        QTemporaryDir project;
        const QString root = project.path();
        QVERIFY(je::findDevContainers(root).isEmpty());
        for (const auto& name : {".devcontainer/b/devcontainer.json", ".devcontainer/devcontainer.json", ".devcontainer.json"}) {
            QVERIFY(writeFile(root + '/' + name, R"({"build": {"dockerfile": "Dockerfile"}})"));
        }
        QCOMPARE(je::findDevContainers(root),
                 QStringList({root + "/.devcontainer/devcontainer.json", root + "/.devcontainer.json", root + "/.devcontainer/b/devcontainer.json"}));
        QVERIFY(writeFile(root + "/.devcontainer/Dockerfile", "FROM a"));
        const QString file = root + "/.devcontainer/devcontainer.json";
        const auto before = je::readDevContainer(root, file, {});
        QCOMPARE(before.error, QString());
        QVERIFY(writeFile(root + "/.devcontainer/Dockerfile", "FROM b"));
        const auto after = je::readDevContainer(root, file, {});
        QCOMPARE(after.id, before.id);
        QVERIFY(after.fingerprint != before.fingerprint);
        QVERIFY(je::readDevContainer(root, root + "/.devcontainer.json", {}).id != before.id);
    }

    void opensRunsAndStopsFromTheWindow() {
        QTemporaryDir state;
        // 資料夾刪得掉之前要先離開它 / The folder can only be deleted after leaving it.
        const auto leave = qScopeGuard([this] { QDir::setCurrent(directory_); });
        const QString project = useFakeDocker(state);
        QVERIFY(writeFile(project + "/.devcontainer/devcontainer.json",
                          R"({"name": "Demo", "image": "python:3.12", "containerEnv": {"SECRET": "s"}, "remoteEnv": {"MODE": "dev"},
                              "postCreateCommand": "create", "postStartCommand": "start", "postAttachCommand": "attach"})"));
        QVERIFY(writeFile(project + "/main.py", "print(1)\n"));
        je::MainWindow window;
        window.startWith(project);
        auto* session = window.findChild<je::DevContainerSession*>();
        session->open(project, false);
        QTRY_VERIFY_WITH_TIMEOUT(openBox(window), 10000);
        QVERIFY(openBox(window)->informativeText().contains("python:3.12"));
        // 按下確認之前不會建立任何東西 / Nothing is created before the confirmation.
        QVERIFY(!log(state).contains("\"run\""));
        openBox(window)->findChild<QAbstractButton*>("devContainerCreate")->click();
        QTRY_VERIFY2_WITH_TIMEOUT(session->host().has_value(), qPrintable(problem(window)), 20000);
        QCOMPARE(session->host()->user, QString("vscode"));
        QCOMPARE(bytesOf(state.filePath("environment")), QByteArray("s"));
        QVERIFY(session->publishes(8000) && !session->publishes(5000));
        const auto text = outputOf(window);
        QVERIFY(text.indexOf("ran create") < text.indexOf("ran start") && text.indexOf("ran start") < text.indexOf("ran attach"));
        QVERIFY(window.findChild<QWidget*>("DevContainerLabel")->isVisibleTo(&window));

        // 執行目前的檔案：在容器裡跑，不上傳 / Running the current file happens in the container, with no upload.
        QVERIFY(window.openFile(project + "/main.py"));
        runCurrentFile(window);
        QTRY_VERIFY_WITH_TIMEOUT(outputOf(window).contains("inside"), 20000);
        const auto spec = QJsonDocument::fromJson(bytesOf(state.filePath("spec"))).object();
        QCOMPARE(spec.value("args").toArray().first().toString(), QString("/workspaces/app/main.py"));
        QVERIFY(log(state).contains("\"-u\",\"vscode\",\"-e\",\"MODE\""));

        QProcessEnvironment environment;
        const auto terminal = session->terminalCommand(environment);
        QVERIFY(terminal.join(u' ').contains("exec -i -t -u vscode -e MODE -w /workspaces/app " + QString(kContainerId) + " /bin/sh"));
        QCOMPARE(environment.value("MODE"), QString("dev"));

        session->close();
        QVERIFY(!session->host() && session->terminalCommand(environment).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(state.filePath("running")), 10000);

        // 再開一次：啟動同一個容器，不再問，也不重跑建立時的指令 / Opening again starts the same container without asking
        // and without the creation commands.
        const auto runs = log(state).count("\"run\"");
        const auto creations = log(state).count("\"create\"");
        session->open(project, false);
        QTRY_VERIFY_WITH_TIMEOUT(session->host().has_value(), 20000);
        QCOMPARE(log(state).count("\"run\""), runs);
        QCOMPARE(log(state).count("\"create\""), creations);
        session->close();
        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(state.filePath("running")), 10000);
    }

    void failuresAreExplainedAndLeaveTheProjectHere() {
        QTemporaryDir state;
        // 資料夾刪得掉之前要先離開它 / The folder can only be deleted after leaving it.
        const auto leave = qScopeGuard([this] { QDir::setCurrent(directory_); });
        const QString project = useFakeDocker(state);
        je::MainWindow window;
        window.startWith(project);
        auto* session = window.findChild<je::DevContainerSession*>();
        const auto failure = [&] {
            [&] { QTRY_VERIFY_WITH_TIMEOUT(openBox(window), 10000); }();
            const QString text = openBox(window) ? openBox(window)->text() : QString();
            if (auto* box = openBox(window)) {
                box->close();
            }
            return text;
        };
        session->open(project, false);
        QVERIFY(failure().contains(".devcontainer/devcontainer.json"));
        QTRY_VERIFY(!openBox(window));

        const QString file = project + "/.devcontainer/devcontainer.json";
        QVERIFY(writeFile(file, R"({"image": "a", "postCreateCommand": "fail"})"));
        QVERIFY(writeFile(state.filePath("down"), ""));
        session->open(project, false);
        QVERIFY(failure().contains("did not answer"));
        QTRY_VERIFY(!openBox(window));

        QVERIFY(QFile::remove(state.filePath("down")));
        session->open(project, false);
        QTRY_VERIFY_WITH_TIMEOUT(openBox(window), 10000);
        openBox(window)->findChild<QAbstractButton*>("devContainerCreate")->click();
        QTRY_VERIFY_WITH_TIMEOUT(openBox(window) && openBox(window)->text().contains("step failed"), 20000);
        openBox(window)->close();
        QVERIFY(!session->host() && !session->isOpening());
        // 建立的指令沒成功，所以下次還會再跑 / The creation command did not succeed, so the next opening runs it again.
        QVERIFY(!QFile::exists(state.filePath("ready")));
        QTRY_VERIFY(!openBox(window));

        QVERIFY(writeFile(file, R"({"image": "b"})"));
        session->open(project, false);
        QVERIFY(failure().contains("changed"));
        QTRY_VERIFY(!session->isOpening());
    }

    void realContainers_data() {
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<bool>("compose");
        QTest::addColumn<bool>("features");
        const QByteArray commands = R"(, "containerEnv": {"SECRET": "${localEnv:JEDITOR_TEST_SECRET}"},
            "remoteEnv": {"PATH": "${containerEnv:PATH}:/extra", "MODE": "dev"}, "postCreateCommand": "echo made > made.txt"})";
        QTest::newRow("image") << QByteArray(R"({"image": "python:3.12-alpine")" + commands) << false << false;
        QTest::newRow("dockerfile") << QByteArray(R"({"build": {"dockerfile": "Dockerfile", "args": {"BASE": "python:3.12-alpine"}},
            "remoteUser": "nobody")" + commands).replace("echo made > made.txt", "true") << false << false;
        QTest::newRow("compose") << QByteArray(R"({"dockerComposeFile": "compose.yml", "service": "app", "workspaceFolder": "/work",
            "overrideCommand": true, "mounts": ["source=jeditor-test-cache,target=/cache,type=volume"])" + commands) << true << false;
        QTest::newRow("features") << QByteArray(R"({"image": "python:3.12-slim",
            "features": {"ghcr.io/devcontainers/features/common-utils:2": {"installZsh": false, "upgradePackages": false}})" + commands)
                                  << false << true;
    }

    // 用真的 Docker 開啟、執行、停止再開。只有 JEDITOR_TEST_DOCKER=1 才執行，會下載映像；最後刪掉自己建立的容器。
    // Open, run, stop and open again with real Docker. Needs JEDITOR_TEST_DOCKER=1 and downloads images; the containers it
    // created are removed at the end.
    void realContainers() {
        QFETCH(QByteArray, json);
        QFETCH(bool, compose);
        QFETCH(bool, features);
        if (qEnvironmentVariable("JEDITOR_TEST_DOCKER") != "1") {
            QSKIP("Set JEDITOR_TEST_DOCKER=1 to use local containers.");
        }
        if (features && !qEnvironmentVariableIsSet("JEDITOR_TEST_DEVCONTAINER_CLI")) {
            QSKIP("Set JEDITOR_TEST_DEVCONTAINER_CLI=1 with the devcontainer command on PATH to test Features.");
        }
        qputenv("JEDITOR_TEST_SECRET", "sentinel-secret");
        QTemporaryDir folder;
        const auto leave = qScopeGuard([this] { QDir::setCurrent(directory_); });
        const QString project = QDir::cleanPath(QFileInfo(folder.path()).canonicalFilePath()) + "/Demo App";
        const QString file = project + "/.devcontainer/devcontainer.json";
        QVERIFY(writeFile(file, json));
        QVERIFY(writeFile(project + "/.devcontainer/Dockerfile", "ARG BASE\nFROM $BASE\nENV BUILT=yes\n"));
        QVERIFY(writeFile(project + "/.devcontainer/compose.yml",
                          "services:\n  app:\n    image: python:3.12-alpine\n    volumes: [\"..:/work\"]\n"));
        QVERIFY(writeFile(project + "/main.py", "import os\nprint(os.getcwd(), os.environ['SECRET'], os.environ['MODE'], os.environ['PATH'][-6:], "
                                                "os.environ.get('USER', ''), os.getuid())\n"));
        const auto config = je::readDevContainer(project, file, QProcessEnvironment::systemEnvironment());
        const auto cleanup = qScopeGuard([&] {
            const auto ids = je::parseContainerIds(docker(je::devContainerListArguments(config)));
            if (compose) {
                docker({"compose", "-p", je::devContainerComposeProject(config), "down", "-v"});
            } else if (!ids.isEmpty()) {
                docker(QStringList{"rm", "-f"} + ids);
            }
            docker({"rmi", "jeditor-devcontainer:" + config.id});
        });
        je::MainWindow window;
        window.startWith(project);
        auto* session = window.findChild<je::DevContainerSession*>();
        session->open(project, false);
        QTRY_VERIFY_WITH_TIMEOUT(openBox(window), 30000);
        auto* create = openBox(window)->findChild<QAbstractButton*>("devContainerCreate");
        QVERIFY2(create, qPrintable(problem(window)));
        create->click();
        QTRY_VERIFY2_WITH_TIMEOUT(session->host().has_value(), qPrintable(problem(window)), 200000);
        QVERIFY(!outputOf(window).contains("sentinel-secret"));
        closeBoxes(window);
        QCOMPARE(QFile::exists(project + "/made.txt"), session->host()->user != "nobody");
        QVERIFY(window.openFile(project + "/main.py"));
        runCurrentFile(window);
        // 程式自己印出來的值照舊顯示，只有開啟容器時的輸出會遮 / What the program prints itself is shown; only the output of
        // opening the container is masked.
        const QString line = session->host()->root + " sentinel-secret dev /extra";
        QTRY_VERIFY2_WITH_TIMEOUT(outputOf(window).contains(line), qPrintable(problem(window)), 60000);
        QCOMPARE(outputOf(window).contains(line + "  65534"), session->host()->user == "nobody");
        const QString id = session->host()->address;
        session->close();
        QTRY_VERIFY_WITH_TIMEOUT(docker({"inspect", "-f", "{{.State.Running}}", id}).startsWith("false"), 30000);
        QFile::remove(project + "/made.txt");
        session->open(project, false);
        QTRY_VERIFY2_WITH_TIMEOUT(session->host().has_value(), qPrintable(problem(window)), 100000);
        closeBoxes(window);
        // 同一個容器，建立時的指令沒有重跑 / The same container, and the creation command did not run again.
        QCOMPARE(session->host()->address, id);
        QVERIFY(!QFile::exists(project + "/made.txt"));
        session->close();
        QTRY_VERIFY_WITH_TIMEOUT(docker({"inspect", "-f", "{{.State.Running}}", id}).startsWith("false"), 30000);
    }

private:
    static QByteArray docker(const QStringList& arguments) {
        QProcess process;
        process.start("docker", arguments);
        process.waitForFinished(120000);
        return process.readAllStandardOutput();
    }

    static void closeBoxes(je::MainWindow& window) {
        while (auto* box = openBox(window)) {
            box->close();
            QCoreApplication::processEvents();
        }
    }

    static void runCurrentFile(je::MainWindow& window) {
        for (auto* action : window.findChildren<QAction*>()) {
            if (action->text().remove(u'&') == "Run Current File") {
                action->trigger();
                return;
            }
        }
    }

    QString useFakeDocker(QTemporaryDir& state) {
        const QString bin = state.filePath("bin");
        QDir().mkpath(bin);
#ifdef Q_OS_WIN
        const QString client = bin + "/docker.exe";
#else
        const QString client = bin + "/docker";
#endif
        QFile::copy(QCoreApplication::applicationFilePath(), client);
        const QString project = state.filePath("app");
        QDir().mkpath(project);
        const QString root = QDir::cleanPath(QFileInfo(project).canonicalFilePath());
        qputenv(kStateVariable, state.path().toUtf8());
        qputenv("JEDITOR_FAKE_PROJECT", root.toUtf8());
        qputenv("PATH", bin.toUtf8() + QDir::listSeparator().toLatin1() + path_);
        return root;
    }

    static QByteArray log(const QTemporaryDir& state) { return bytesOf(state.filePath("log")); }

    QTemporaryDir settings_;
    QByteArray path_;
    QString directory_;
};

int main(int argc, char* argv[]) {
    if (qEnvironmentVariableIsSet(kStateVariable) && QFileInfo(QString::fromLocal8Bit(argv[0])).completeBaseName() == "docker") {
        QCoreApplication app(argc, argv);
        return FakeDocker(app.arguments().mid(1)).main();
    }
    QApplication app(argc, argv);
    TestDevContainer test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_dev_container.moc"
