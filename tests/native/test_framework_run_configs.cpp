#include "core/FrameworkRun.h"
#include "core/ProjectLifecycle.h"
#include "core/RunConfig.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <atomic>

namespace {

using Kind = je::RunConfig::Kind;

const char kFrameworkWorkspace[] = R"j(<project version="4">
  <component name="RunManager">
    <configuration default="true" type="Python.DjangoServer" factoryName="Django server">
      <option name="port" value="8000" />
    </configuration>
    <configuration name="site" type="Python.DjangoServer" factoryName="Django server">
      <envs>
        <env name="PYTHONUNBUFFERED" value="1" />
        <env name="DJANGO_SETTINGS_MODULE" value="mysite.settings" />
      </envs>
      <option name="WORKING_DIRECTORY" value="$PROJECT_DIR$/backend" />
      <option name="host" value="0.0.0.0" />
      <option name="port" value="8080" />
      <option name="additionalOptions" value="--insecure" />
      <option name="runNoReload" value="true" />
      <option name="useCustomRunCommand" value="false" />
      <option name="customRunCommand" value="" />
    </configuration>
    <configuration name="plus" type="Python.DjangoServer" factoryName="Django server">
      <option name="useCustomRunCommand" value="true" />
      <option name="customRunCommand" value="runserver_plus" />
    </configuration>
    <configuration name="Flask (app.py)" type="Python.FlaskServer">
      <option name="target" value="$PROJECT_DIR$/app.py" />
      <option name="targetType" value="PATH" />
      <option name="additionalOptions" value="--with-threads" />
      <envs>
        <env name="FLASK_DEBUG" value="1" />
      </envs>
    </configuration>
    <configuration name="api" type="PythonConfigurationType" factoryName="Python">
      <option name="SCRIPT_NAME" value="uvicorn" />
      <option name="MODULE_MODE" value="true" />
      <option name="PARAMETERS" value="app.main:api --host 0.0.0.0 --port=9000 --log-level debug" />
    </configuration>
    <configuration name="fast" type="Python.FastAPI">
      <option name="file" value="$PROJECT_DIR$/service/main.py" />
    </configuration>
    <configuration name="serve" type="PythonConfigurationType" factoryName="Python">
      <option name="SCRIPT_NAME" value="http.server" />
      <option name="MODULE_MODE" value="true" />
    </configuration>
    <configuration name="npm" type="js.build_tools.npm" />
  </component>
</project>)j";

void writeFile(const QString& path, const QByteArray& text) {
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(text);
}

QStringList arguments(const je::RunConfig& config, const QString& root) {
    return je::buildRunCommand(config, root, QStringLiteral("python"), QProcessEnvironment()).arguments;
}

const je::RunConfig* named(const QList<je::RunConfig>& configs, const QString& name) {
    for (const je::RunConfig& config : configs) {
        if (config.name == name) {
            return &config;
        }
    }
    return nullptr;
}

}  // namespace

class TestFrameworkRunConfigs : public QObject {
    Q_OBJECT

private slots:
    void djangoServerRunsManagePyWithTheAddressLast() {
        QTemporaryDir project;
        je::RunConfig config = je::frameworkTemplate(Kind::DjangoServer);
        const QString manage = QDir::cleanPath(project.filePath("manage.py"));
        QCOMPARE(arguments(config, project.path()), (QStringList{manage, "runserver", "127.0.0.1:8000"}));
        config.parameters = QStringLiteral("--insecure");
        config.noReload = true;
        config.host = QStringLiteral("::1");
        config.port = 8080;
        QCOMPARE(arguments(config, project.path()), (QStringList{manage, "runserver", "--insecure", "--noreload", "[::1]:8080"}));
        // manage.py 在子資料夾：工作目錄裡的那一個 / manage.py in a subfolder: the one in the working directory.
        config.workingDirectory = QStringLiteral("backend");
        QCOMPARE(arguments(config, project.path()).first(), QDir::cleanPath(project.filePath("backend/manage.py")));
    }

    void djangoSettingsModuleGoesToTheEnvironmentButExplicitVariablesWin() {
        QTemporaryDir project;
        je::RunConfig config = je::frameworkTemplate(Kind::DjangoServer);
        config.settingsModule = QStringLiteral("mysite.settings");
        auto command = je::buildRunCommand(config, project.path(), QStringLiteral("python"), QProcessEnvironment());
        QCOMPARE(command.environment.value("DJANGO_SETTINGS_MODULE"), QStringLiteral("mysite.settings"));
        config.environment = QStringLiteral("DJANGO_SETTINGS_MODULE=mysite.local");
        command = je::buildRunCommand(config, project.path(), QStringLiteral("python"), QProcessEnvironment());
        QCOMPARE(command.environment.value("DJANGO_SETTINGS_MODULE"), QStringLiteral("mysite.local"));
        config.kind = Kind::Flask;
        config.environment.clear();
        command = je::buildRunCommand(config, project.path(), QStringLiteral("python"), QProcessEnvironment());
        QVERIFY(!command.environment.contains("DJANGO_SETTINGS_MODULE"));
    }

    void manageTaskReusesTheServerConfiguration() {
        QTemporaryDir project;
        je::RunConfig server = je::frameworkTemplate(Kind::DjangoServer);
        server.target = QStringLiteral("site/manage.py");
        server.settingsModule = QStringLiteral("site.settings");
        server.beforeLaunch.append({je::BeforeLaunchTask::Kind::RunConfiguration, QStringLiteral("other"), {}, {}, {}, {}});
        const je::RunConfig task = je::manageTaskConfig(server, QStringLiteral(" migrate --plan "));
        QCOMPARE(task.kind, Kind::DjangoManage);
        QCOMPARE(task.name, QStringLiteral("manage.py migrate --plan"));
        QCOMPARE(task.settingsModule, server.settingsModule);
        QVERIFY(task.beforeLaunch.isEmpty());
        QCOMPARE(arguments(task, project.path()),
                 (QStringList{QDir::cleanPath(project.filePath("site/manage.py")), "migrate", "--plan"}));
        QVERIFY(je::manageTaskSuggestions().contains(QStringLiteral("makemigrations")));
        QVERIFY(je::manageTaskSuggestions().contains(QStringLiteral("createsuperuser")));
    }

    void flaskRunsTheModernCli() {
        QTemporaryDir project;
        je::RunConfig config = je::frameworkTemplate(Kind::Flask);
        QCOMPARE(arguments(config, project.path()),
                 (QStringList{"-m", "flask", "run", "--host", "127.0.0.1", "--port", "5000"}));
        config.target = QStringLiteral("app");
        config.frameworkDebug = true;
        config.port = 5001;
        config.parameters = QStringLiteral("--with-threads");
        QCOMPARE(arguments(config, project.path()), (QStringList{"-m", "flask", "--app", "app", "--debug", "run", "--host",
                                                                 "127.0.0.1", "--port", "5001", "--with-threads"}));
        config.target = QStringLiteral("web/app.py");
        QCOMPARE(arguments(config, project.path()).at(3), QDir::cleanPath(project.filePath("web/app.py")));
    }

    void fastApiRunsUvicornWithReload() {
        QTemporaryDir project;
        je::RunConfig config = je::frameworkTemplate(Kind::FastApi);
        QCOMPARE(arguments(config, project.path()),
                 (QStringList{"-m", "uvicorn", "main:app", "--reload", "--host", "127.0.0.1", "--port", "8000"}));
        config.target = QStringLiteral("app.api:server");
        config.noReload = true;
        config.parameters = QStringLiteral("--reload --workers 2");
        QCOMPARE(arguments(config, project.path()),
                 (QStringList{"-m", "uvicorn", "app.api:server", "--host", "127.0.0.1", "--port", "8000", "--workers", "2"}));
    }

    void debuggingTurnsTheReloaderOff() {
        QTemporaryDir project;
        const je::RunConfig django = je::configForDebugger(je::frameworkTemplate(Kind::DjangoServer));
        QVERIFY(arguments(django, project.path()).contains(QStringLiteral("--noreload")));
        const QStringList fastApi = arguments(je::configForDebugger(je::frameworkTemplate(Kind::FastApi)), project.path());
        QVERIFY(!fastApi.contains(QStringLiteral("--reload")));
        je::RunConfig flask = je::frameworkTemplate(Kind::Flask);
        flask.frameworkDebug = true;
        const QStringList flaskArguments = arguments(je::configForDebugger(flask), project.path());
        QVERIFY(flaskArguments.contains(QStringLiteral("--debug")));
        QVERIFY(flaskArguments.contains(QStringLiteral("--no-reload")));
        QCOMPARE(flaskArguments.count(QStringLiteral("--no-debugger")), 1);
        QCOMPARE(arguments(je::configForDebugger(je::configForDebugger(flask)), project.path()).count(QStringLiteral("--no-debugger")), 1);
        // 其他種類照舊 / Other kinds are unchanged.
        je::RunConfig script;
        script.target = QStringLiteral("main.py");
        QCOMPARE(je::configForDebugger(script), script);
        const je::RunConfig manage = je::manageTaskConfig(je::frameworkTemplate(Kind::DjangoServer), QStringLiteral("migrate"));
        QCOMPARE(je::configForDebugger(manage), manage);
    }

    void frameworkFieldsSurviveTheJsonRoundTrip() {
        for (const Kind kind : {Kind::DjangoServer, Kind::DjangoManage, Kind::Flask, Kind::FastApi}) {
            QCOMPARE(je::runKindFromName(je::runKindName(kind)), kind);
            QVERIFY(je::isFrameworkKind(kind));
            QVERIFY(!je::isTestKind(kind));
            je::RunConfig config = je::frameworkTemplate(kind);
            config.host = QStringLiteral("0.0.0.0");
            config.port = 8123;
            config.settingsModule = QStringLiteral("mysite.settings");
            config.noReload = true;
            config.frameworkDebug = true;
            QCOMPARE(je::runConfigsFromJson(je::runConfigsToJson({config})), QList<je::RunConfig>{config});
        }
        QVERIFY(!je::isServerKind(Kind::DjangoManage));
        QVERIFY(!je::isFrameworkKind(Kind::Module));
    }

    void detectsDjangoFlaskAndFastApiInTheProject() {
        QTemporaryDir project;
        writeFile(project.filePath("backend/manage.py"),
                  "import os\nos.environ.setdefault(\"DJANGO_SETTINGS_MODULE\", \"mysite.settings\")\n"
                  "from django.core.management import execute_from_command_line\n");
        writeFile(project.filePath("app.py"), "from flask import Flask\n\napp = Flask(__name__)\n");
        writeFile(project.filePath("src/shop/web.py"), "import flask\nserver = flask.Flask(__name__)\n");
        writeFile(project.filePath("factory/__init__.py"), "from flask import Flask\n\ndef create_app():\n    app = Flask(__name__)\n    return app\n");
        writeFile(project.filePath("api/main.py"), "from fastapi import FastAPI\n\napi: FastAPI = FastAPI(title='x')\n");
        // 虛擬環境、隱藏資料夾與太深的檔案都不算 / Virtual environments, hidden folders and deep files do not count.
        writeFile(project.filePath("venv/lib/site.py"), "from fastapi import FastAPI\napp = FastAPI()\n");
        writeFile(project.filePath("tools/env/pyvenv.cfg"), "home = x\n");
        writeFile(project.filePath("tools/env/hidden.py"), "from fastapi import FastAPI\napp = FastAPI()\n");
        writeFile(project.filePath(".cache/x.py"), "from fastapi import FastAPI\napp = FastAPI()\n");
        writeFile(project.filePath("a/b/c/deep.py"), "from fastapi import FastAPI\napp = FastAPI()\n");
        writeFile(project.filePath("bad-name/app.py"), "from flask import Flask\napp = Flask(__name__)\n");

        const je::FrameworkScan scan = je::detectWebFrameworks(project.path());
        QVERIFY(!scan.limited);
        QCOMPARE(scan.configs.size(), 5);
        const je::RunConfig& django = scan.configs.first();
        QCOMPARE(django.kind, Kind::DjangoServer);
        QCOMPARE(django.target, QStringLiteral("backend/manage.py"));
        QCOMPARE(django.workingDirectory, QStringLiteral("backend"));
        QCOMPARE(django.settingsModule, QStringLiteral("mysite.settings"));
        QStringList flask;
        QStringList fastApi;
        for (const je::RunConfig& config : scan.configs) {
            (config.kind == Kind::Flask ? flask : fastApi).append(config.target);
        }
        fastApi.removeAll(django.target);
        QCOMPARE(flask, (QStringList{"app", "factory", "shop.web:server"}));
        QCOMPARE(fastApi, QStringList{"api.main:api"});
        QVERIFY(named(scan.configs, QStringLiteral("Flask (app.py)")) != nullptr);
        QVERIFY(named(scan.configs, QStringLiteral("FastAPI (api.main:api)")) != nullptr);
    }

    void detectionIgnoresAProjectWithoutFrameworks() {
        QTemporaryDir project;
        writeFile(project.filePath("main.py"), "print('Flask and FastAPI are only words here')\n");
        writeFile(project.filePath("manage.py"), "print('hello')\n");
        QVERIFY(je::detectWebFrameworks(project.path()).configs.isEmpty());
        QVERIFY(je::detectWebFrameworks(QString()).configs.isEmpty());
        const std::atomic_bool cancelled{true};
        writeFile(project.filePath("app.py"), "from flask import Flask\napp = Flask(__name__)\n");
        QVERIFY(je::detectWebFrameworks(project.path(), &cancelled).configs.isEmpty());
    }

    void importsPyCharmFrameworkConfigurations() {
        // 根目錄要是這個平台的絕對路徑：Linux 與 macOS 上 C:/ 開頭不算 / The root must be absolute on this platform:
        // on Linux and macOS a path starting with C:/ is not.
        const QString root = QDir::cleanPath(QDir::rootPath() + QStringLiteral("work/site"));
        const QList<je::RunConfig> configs = je::parsePyCharmRunConfigs(QString::fromUtf8(kFrameworkWorkspace), root);
        QCOMPARE(configs.size(), 6);
        const je::RunConfig* site = named(configs, QStringLiteral("site"));
        QVERIFY(site != nullptr);
        QCOMPARE(site->kind, Kind::DjangoServer);
        QCOMPARE(site->host, QStringLiteral("0.0.0.0"));
        QCOMPARE(site->port, 8080);
        QCOMPARE(site->parameters, QStringLiteral("--insecure"));
        QVERIFY(site->noReload);
        QCOMPARE(site->settingsModule, QStringLiteral("mysite.settings"));
        QCOMPARE(site->environment, QStringLiteral("PYTHONUNBUFFERED=1"));
        QCOMPARE(site->workingDirectory, root + QStringLiteral("/backend"));
        const je::RunConfig* plus = named(configs, QStringLiteral("plus"));
        QVERIFY(plus != nullptr);
        QCOMPARE(plus->kind, Kind::DjangoManage);
        QCOMPARE(plus->parameters, QStringLiteral("runserver_plus 127.0.0.1:8000"));
        const je::RunConfig* flask = named(configs, QStringLiteral("Flask (app.py)"));
        QVERIFY(flask != nullptr);
        QCOMPARE(flask->kind, Kind::Flask);
        QCOMPARE(flask->target, root + QStringLiteral("/app.py"));
        QCOMPARE(flask->parameters, QStringLiteral("--with-threads"));
        QVERIFY(flask->frameworkDebug);
        QVERIFY(flask->environment.isEmpty());
        const je::RunConfig* api = named(configs, QStringLiteral("api"));
        QVERIFY(api != nullptr);
        QCOMPARE(api->kind, Kind::FastApi);
        QCOMPARE(api->target, QStringLiteral("app.main:api"));
        QCOMPARE(api->host, QStringLiteral("0.0.0.0"));
        QCOMPARE(api->port, 9000);
        QVERIFY(api->noReload);
        QCOMPARE(api->parameters, QStringLiteral("--log-level debug"));
        const je::RunConfig* fast = named(configs, QStringLiteral("fast"));
        QVERIFY(fast != nullptr);
        QCOMPARE(fast->kind, Kind::FastApi);
        QCOMPARE(fast->target, QStringLiteral("service.main:app"));
        // 不是框架的設定照舊 / Configurations that are no framework keep their old handling.
        const je::RunConfig* serve = named(configs, QStringLiteral("serve"));
        QVERIFY(serve != nullptr);
        QCOMPARE(serve->kind, Kind::Module);
        QVERIFY(named(configs, QStringLiteral("npm")) == nullptr);
    }

    void serverUrlsInTheConsoleOpenLocally() {
        const QString django = QStringLiteral("Starting development server at http://127.0.0.1:8000/");
        QCOMPARE(je::consoleUrlAt(django, django.indexOf(QStringLiteral("http")) + 3), QStringLiteral("http://127.0.0.1:8000/"));
        QVERIFY(je::consoleUrlAt(django, 2).isEmpty());
        const QString uvicorn = QStringLiteral("INFO:     Uvicorn running on http://0.0.0.0:8000 (Press CTRL+C to quit)");
        QCOMPARE(je::consoleUrlAt(uvicorn, uvicorn.indexOf(QStringLiteral("0.0.0.0"))), QStringLiteral("http://127.0.0.1:8000"));
        const QString flask = QStringLiteral(" * Running on http://[::]:5000.");
        QCOMPARE(je::consoleUrlAt(flask, flask.indexOf(QStringLiteral("5000"))), QStringLiteral("http://127.0.0.1:5000"));
        QVERIFY(je::consoleUrlAt(flask, flask.size() - 1).isEmpty());
        QVERIFY(je::consoleUrlAt(QStringLiteral("file:///etc/passwd"), 3).isEmpty());
    }

    void newProjectTemplatesCreateTheirRunConfiguration() {
        const struct {
            je::ProjectTemplate kind;
            const char* entry;
            Kind run;
            const char* target;
        } cases[] = {
            {je::ProjectTemplate::Django, "manage.py", Kind::DjangoServer, ""},
            {je::ProjectTemplate::Flask, "app.py", Kind::Flask, "app"},
            {je::ProjectTemplate::FastApi, "main.py", Kind::FastApi, "main:app"},
        };
        for (const auto& sample : cases) {
            QTemporaryDir project;
            const QList<je::ProjectFile> files = je::projectTemplateFiles(sample.kind, true);
            QVERIFY(!files.isEmpty());
            for (const je::ProjectFile& file : files) {
                writeFile(project.filePath(file.path), file.text.toUtf8());
            }
            QVERIFY(QFileInfo(project.filePath(sample.entry)).isFile());
            QVERIFY(QFileInfo(project.filePath("requirements.txt")).isFile());
            const QList<je::RunConfig> imported = je::importPyCharmRunConfigs(project.path()).items;
            QCOMPARE(imported.size(), 1);
            QCOMPARE(imported.first().kind, sample.run);
            QCOMPARE(imported.first().target, QString::fromLatin1(sample.target));
            // 偵測也認得範本 / Detection recognises the template too.
            const je::FrameworkScan scan = je::detectWebFrameworks(project.path());
            QCOMPARE(scan.configs.size(), 1);
            QCOMPARE(scan.configs.first().kind, sample.run);
        }
        const auto django = je::projectTemplateFiles(je::ProjectTemplate::Django, false);
        const auto settings = std::find_if(django.cbegin(), django.cend(),
                                           [](const je::ProjectFile& file) { return file.path == "config/settings.py"; });
        QVERIFY(settings != django.cend());
        QVERIFY(!settings->text.contains(QStringLiteral("{SECRET_KEY}")));
        QVERIFY(je::frameworkTemplateFiles(je::ProjectTemplate::PurePython).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestFrameworkRunConfigs)
#include "test_framework_run_configs.moc"
