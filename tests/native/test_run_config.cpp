#include "core/RunConfig.h"
#include "core/ProjectLayout.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

namespace {

const char kWorkspace[] = R"j(<project version="4">
  <component name="RunManager" selected="Python.start">
    <configuration default="true" type="PythonConfigurationType" factoryName="Python">
      <option name="SCRIPT_NAME" value="" />
    </configuration>
    <configuration name="start" type="PythonConfigurationType" factoryName="Python" temporary="true">
      <option name="ENV_FILES" value="$PROJECT_DIR$/.env" />
      <option name="INTERPRETER_OPTIONS" value="-X utf8" />
      <envs>
        <env name="PYTHONUNBUFFERED" value="1" />
        <env name="MODE" value="dev" />
      </envs>
      <option name="SDK_HOME" value="" />
      <option name="WORKING_DIRECTORY" value="$PROJECT_DIR$/exe" />
      <option name="SCRIPT_NAME" value="$PROJECT_DIR$/exe/start.py" />
      <option name="PARAMETERS" value="--fast &quot;two words&quot;" />
      <option name="MODULE_MODE" value="false" />
    </configuration>
    <configuration name="serve" type="PythonConfigurationType" factoryName="Python">
      <option name="SCRIPT_NAME" value="http.server" />
      <option name="MODULE_MODE" value="true" />
    </configuration>
    <configuration name="pytest in tests" type="tests" factoryName="py.test">
      <option name="_new_target" value="&quot;$PROJECT_DIR$/tests&quot;" />
      <option name="_new_targetType" value="&quot;PATH&quot;" />
    </configuration>
    <configuration name="npm" type="js.build_tools.npm" />
  </component>
</project>)j";

}  // namespace

class TestRunConfig : public QObject {
    Q_OBJECT

private slots:
    void readsSharedRunFiles() {
        QTemporaryDir project;
        QVERIFY(QDir(project.path()).mkpath(".run"));
        QFile file(project.filePath(".run/shared.run.xml"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(kWorkspace);
        file.close();
        const auto shared = je::importPyCharmRunConfigs(project.path()).items;
        QVERIFY(!shared.isEmpty());
        QCOMPARE(shared.first().name, "start");
    }

    void oversizedEnvironmentNeverStartsAPartiallyConfiguredRun() {
        QTemporaryDir project;
        QFile file(project.filePath(".env"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("MODE=bad\n#");
        QVERIFY(file.resize(1024 * 1024 + 1));
        file.close();
        je::RunConfig config;
        config.target = "app.py";
        config.envFile = ".env";
        const auto command = je::buildRunCommand(config, project.path(), "python", {});
        QVERIFY(command.program.isEmpty());
    }

    void rootOrderExclusionsAndExistingPythonPathArePreserved() {
        QTemporaryDir dir;
        const auto app = dir.filePath("app");
        QVERIFY(QDir().mkpath(dir.filePath("app/src")));
        je::ProjectLayout layout(app);
        QVERIFY(layout.mark("src", je::FolderRole::Sources));
        QVERIFY(layout.mark("qa", je::FolderRole::Tests));
        QVERIFY(layout.mark(dir.filePath("library"), je::FolderRole::Content));
        QVERIFY(layout.mark(dir.filePath("library/source files"), je::FolderRole::Sources));
        je::RunConfig config;
        config.target = "main.py";
        QProcessEnvironment env;
        env.insert("PYTHONPATH", "existing");
        const auto pythonPath = [&] {
            const auto command = je::buildRunCommand(config, layout, "python.exe", env);
            return QDir::fromNativeSeparators(command.environment.value("PYTHONPATH")).split(QDir::listSeparator());
        };
        QCOMPARE(pythonPath(), (QStringList{app, dir.filePath("app/src"), dir.filePath("app/qa"), dir.filePath("library"),
                                            dir.filePath("library/source files"), "existing"}));
        QVERIFY(layout.mark("src", je::FolderRole::Excluded));
        QVERIFY(layout.mark(dir.filePath("library/source files"), je::FolderRole::Excluded));
        QCOMPARE(pythonPath(), (QStringList{app, dir.filePath("app/qa"), dir.filePath("library"), "existing"}));
    }

    void shellScriptsUseFileArgumentsAndNeverProjectPython() {
        QTemporaryDir root;
        je::RunConfig config;
        config.name = "Build";
        config.kind = je::RunConfig::Kind::Shell;
        config.target = "build & test.sh";
        config.interpreter = "C:/Program Files/Git/bin/bash.exe";
        config.interpreterOptions = "-eu";
        config.parameters = R"("a b" & $HOME)";
        config.environment = "MODE=test";
        const auto command = [&] { return je::buildRunCommand(config, root.path(), "python.exe", QProcessEnvironment()); };
        QCOMPARE(je::runConfigsFromJson(je::runConfigsToJson({config})).value(0), config);
        QVERIFY(!je::isTestKind(config.kind));
        QCOMPARE(command().program, config.interpreter);
        QCOMPARE(command().arguments, (QStringList{"-eu", root.filePath(config.target), "a b", "&", "$HOME"}));
        QCOMPARE(command().environment.value("MODE"), QString("test"));
        QVERIFY(!command().environment.contains("PYTHONPATH"));
        config.interpreter = "pwsh";
        config.interpreterOptions = "-NoProfile";
        config.target = "build.ps1";
        QCOMPARE(command().arguments, (QStringList{"-NoProfile", "-File", root.filePath(config.target), "a b", "&", "$HOME"}));
        for (const QString& invalid : QStringList{"", "cmd.exe", "run.BAT", "wrapper.cmd"}) {
            config.interpreter = invalid;
            QVERIFY(command().program.isEmpty());
        }
        config.interpreter = "bash";
        config.target.clear();
        QVERIFY(command().program.isEmpty());
    }

    void pycharmConfigurationsAreImported() {
        const QList<je::RunConfig> configs = je::parsePyCharmRunConfigs(kWorkspace, "C:/p");
        QCOMPARE(configs.size(), 3);
        QCOMPARE(configs[0].name, QString("start"));
        QCOMPARE(configs[0].kind, je::RunConfig::Kind::Script);
        QCOMPARE(configs[0].target, QString("C:/p/exe/start.py"));
        QCOMPARE(configs[0].workingDirectory, QString("C:/p/exe"));
        QCOMPARE(configs[0].parameters, QString("--fast \"two words\""));
        QCOMPARE(configs[0].environment, QString("PYTHONUNBUFFERED=1;MODE=dev"));
        QCOMPARE(configs[0].envFile, QString("C:/p/.env"));
        QCOMPARE(configs[1].kind, je::RunConfig::Kind::Module);
        QCOMPARE(configs[1].target, QString("http.server"));
        QCOMPARE(configs[2].kind, je::RunConfig::Kind::Pytest);
        QCOMPARE(configs[2].target, QString("C:/p/tests"));
    }

    void dotEnvFilesFollowTheUsualRules() {
        const auto pairs = je::parseDotEnv("# comment\nexport A=1\nB = \"two words\"\nC='x # y'\nD=plain # note\nbroken\n");
        QCOMPARE(pairs.size(), 4);
        QCOMPARE(pairs[0], (std::pair<QString, QString>{"A", "1"}));
        QCOMPARE(pairs[1].second, QString("two words"));
        QCOMPARE(pairs[2].second, QString("x # y"));
        QCOMPARE(pairs[3].second, QString("plain"));
    }

    void theCommandHonoursKindParametersAndEnvironment() {
        QTemporaryDir root;
        QDir(root.path()).mkpath("src");
        QFile env(root.filePath(".env"));
        QVERIFY(env.open(QIODevice::WriteOnly));
        env.write("MODE=file\nTOKEN=abc\n");
        env.close();
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Script;
        config.target = "app/main.py";
        config.parameters = "--name \"a b\"";
        config.interpreterOptions = "-X utf8";
        config.envFile = ".env";
        config.environment = "MODE=config";
        const je::RunCommand command = je::buildRunCommand(config, root.path(), "py.exe", QProcessEnvironment());
        QCOMPARE(command.program, QString("py.exe"));
        QCOMPARE(command.arguments, (QStringList{"-X", "utf8", root.filePath("app/main.py"), "--name", "a b"}));
        QCOMPARE(command.workingDirectory, root.path());
        QCOMPARE(command.environment.value("MODE"), QString("config"));
        QCOMPARE(command.environment.value("TOKEN"), QString("abc"));
        QVERIFY(command.environment.value("PYTHONPATH").contains(QDir::toNativeSeparators(root.filePath("src"))));

        config.kind = je::RunConfig::Kind::Pytest;
        config.target.clear();
        config.parameters = "-x";
        config.interpreterOptions.clear();
        QCOMPARE(je::buildRunCommand(config, root.path(), "py", {}).arguments, (QStringList{"-m", "pytest", "-x"}));
    }

    void unittestAndDoctestUseTheEmbeddedRunner() {
        QTemporaryDir root;
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Unittest;
        config.target = "tests/test_a.py::Case::test_x";
        const je::RunCommand command = je::buildRunCommand(config, root.path(), "py", {});
        QVERIFY(command.arguments.value(0).endsWith("jeditor_test_runner.py"));
        QVERIFY(QFileInfo::exists(command.arguments.value(0)));
        QCOMPARE(command.arguments.mid(1), (QStringList{"--mode=unittest", "tests/test_a.py::Case::test_x"}));
        config.kind = je::RunConfig::Kind::Doctest;
        QCOMPARE(je::buildRunCommand(config, root.path(), "py", {}).arguments.value(1), QString("--mode=doctest"));
        // 自動偵測：這個直譯器沒有 pytest，就退回 unittest / Auto-detect: no pytest here, so unittest.
        config.kind = je::RunConfig::Kind::Tests;
        QCOMPARE(je::buildRunCommand(config, root.path(), root.filePath("Scripts/python.exe"), {}).arguments.value(1),
                 QString("--mode=unittest"));
        QVERIFY(je::isTestKind(je::RunConfig::Kind::Doctest));
        QCOMPARE(je::runKindFromName("doctest"), je::RunConfig::Kind::Doctest);
    }

    void externalToolsLaunchAsModulesAndKeepTheirOwnOptions() {
        using Kind = je::RunConfig::Kind;
        QTemporaryDir root;
        QVERIFY(root.isValid());
        je::RunConfig config;
        config.name = "tool";
        config.interpreterOptions = "-B";
        const auto args = [&] {
            return je::buildRunCommand(config, root.path(), "py", {}).arguments;
        };
        for (auto kind : {Kind::Tox, Kind::Sphinx, Kind::Trial, Kind::Nose}) {
            config.kind = kind;
            QVERIFY(!je::isTestKind(kind));
            QCOMPARE(je::runConfigsFromJson(je::runConfigsToJson({config})), QList<je::RunConfig>{config});
        }
        config.kind = Kind::Tox;
        QCOMPARE(args(), (QStringList{"-B", "-m", "tox"}));
        config.target = "py311,py312";
        config.parameters = "-- -x";
        QCOMPARE(args(), (QStringList{"-B", "-m", "tox", "-e", "py311,py312", "--", "-x"}));
        config.kind = Kind::Trial;
        config.target = "pkg.tests";
        config.parameters = "--reporter=verbose";
        QCOMPARE(args(), (QStringList{"-B", "-m", "twisted.trial", "--reporter=verbose", "pkg.tests"}));
        config.target.clear();
        config.parameters.clear();
        QCOMPARE(args(), (QStringList{"-B", "-m", "twisted.trial", "tests"}));
        config.kind = Kind::Nose;
        QCOMPARE(args(), (QStringList{"-B", "-m", "nose"}));
        config.target = "test folder";
        config.parameters = "-v";
        QCOMPARE(args(), (QStringList{"-B", "-m", "nose", "-v", "test folder"}));
    }

    void sphinxBuildUsesProjectRelativeSourceAndOutput() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        je::RunConfig config;
        config.name = "docs";
        config.kind = je::RunConfig::Kind::Sphinx;
        QCOMPARE(je::buildRunCommand(config, root.path(), "py", {}).arguments,
                 (QStringList{"-m", "sphinx", root.filePath("docs"), root.filePath("docs/_build/html")}));
        config.target = "doc source";
        config.outputDirectory = "build/text";
        config.parameters = "-b text -W";
        QCOMPARE(je::buildRunCommand(config, root.path(), "py", {}).arguments,
                 (QStringList{"-m", "sphinx", "-b", "text", "-W", root.filePath("doc source"), root.filePath("build/text")}));
        QCOMPARE(je::runConfigsFromJson(je::runConfigsToJson({config})), QList<je::RunConfig>{config});
    }

    void configurationsRoundTripThroughJson() {
        je::RunConfig config;
        config.name = "serve";
        config.kind = je::RunConfig::Kind::Module;
        config.target = "http.server";
        config.environment = "A=1";
        QCOMPARE(je::runConfigsFromJson(je::runConfigsToJson({config})), QList<je::RunConfig>{config});
    }

    void testFilesRunUnderPytest() {
        QCOMPARE(je::configForFile("C:/p/tests/test_app.py").kind, je::RunConfig::Kind::Pytest);
        QCOMPARE(je::configForFile("C:/p/app.py").kind, je::RunConfig::Kind::Script);
        QCOMPARE(je::configForFile("C:/p/app.py").name, QString("app"));
    }
};

QTEST_GUILESS_MAIN(TestRunConfig)
#include "test_run_config.moc"
