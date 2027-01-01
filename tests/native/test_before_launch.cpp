#include "core/BeforeLaunch.h"
#include "core/RunConfig.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 30000;

const char kWorkspace[] = R"j(<project version="4">
  <component name="RunManager">
    <configuration name="prepare" type="PythonConfigurationType" factoryName="Python">
      <option name="SCRIPT_NAME" value="$PROJECT_DIR$/prepare.py" />
      <method v="2" />
    </configuration>
    <configuration name="main" type="PythonConfigurationType" factoryName="Python" activateToolWindowBeforeRun="false">
      <option name="SCRIPT_NAME" value="$PROJECT_DIR$/main.py" />
      <method v="2">
        <option name="RunConfigurationTask" enabled="true" run_configuration_name="prepare" run_configuration_type="PythonConfigurationType" />
        <option name="ToolBeforeRunTask" enabled="true" actionId="Tool_External Tools_lint" />
        <option name="RunConfigurationTask" enabled="false" run_configuration_name="skipped" />
        <option name="Make" enabled="true" />
      </method>
      <option name="PARAMETERS" value="--fast" />
    </configuration>
  </component>
</project>)j";

je::BeforeLaunchTask runTask(const QString& name) {
    je::BeforeLaunchTask task;
    task.kind = je::BeforeLaunchTask::Kind::RunConfiguration;
    task.configuration = name;
    return task;
}

je::BeforeLaunchTask commandTask(const QString& program, const QString& arguments) {
    je::BeforeLaunchTask task;
    task.program = program;
    task.arguments = arguments;
    return task;
}

je::RunConfig config(const QString& name, QList<je::BeforeLaunchTask> tasks = {}) {
    je::RunConfig result;
    result.name = name;
    result.target = name + QStringLiteral(".py");
    result.beforeLaunch = std::move(tasks);
    return result;
}

QString testPython() {
    const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
    return QFile::exists(python) ? python : QString();
}

// 把一個記號附加到記錄檔，用來確認執行順序 / Append a mark to the log, to check the order of execution.
je::BeforeLaunchTask appendMark(const QString& python, const QString& log, const QString& mark) {
    return commandTask(python, QStringLiteral(R"j(-c "import sys; open(sys.argv[1], 'a').write(sys.argv[2])" "%1" %2)j")
                                   .arg(log, mark));
}

QString readLog(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

}  // namespace

class TestBeforeLaunch : public QObject {
    Q_OBJECT

private slots:
    void tasksSurviveAJsonRoundTrip() {
        je::RunConfig original = config(QStringLiteral("main"), {runTask(QStringLiteral("prepare")),
                                                                 commandTask(QStringLiteral("ruff"), QStringLiteral("check \"src dir\""))});
        original.beforeLaunch[1].workingDirectory = QStringLiteral("tools");
        original.beforeLaunch[1].name = QStringLiteral("lint");
        original.activateToolWindow = false;
        const QList<je::RunConfig> loaded = je::runConfigsFromJson(je::runConfigsToJson({original}));
        QCOMPARE(loaded.size(), 1);
        QVERIFY(loaded.first() == original);
    }

    void olderFilesWithoutTasksStillLoad() {
        const QJsonArray array{QJsonObject{{"name", "old"}, {"kind", "script"}, {"target", "a.py"}}};
        const QList<je::RunConfig> loaded = je::runConfigsFromJson(array);
        QCOMPARE(loaded.size(), 1);
        QVERIFY(loaded.first().beforeLaunch.isEmpty());
        QVERIFY(loaded.first().activateToolWindow);
    }

    void pycharmBeforeLaunchTasksAreImported() {
        const QList<je::RunConfig> configs = je::parsePyCharmRunConfigs(kWorkspace, QStringLiteral("C:/p"));
        QCOMPARE(configs.size(), 2);
        QVERIFY(configs[0].beforeLaunch.isEmpty());
        QVERIFY(configs[0].activateToolWindow);
        const je::RunConfig& main = configs[1];
        QVERIFY(!main.activateToolWindow);
        // <method> 不能吃掉後面的選項 / <method> must not swallow the options after it.
        QCOMPARE(main.parameters, QStringLiteral("--fast"));
        QCOMPARE(main.beforeLaunch.size(), 2);
        QCOMPARE(main.beforeLaunch[0].kind, je::BeforeLaunchTask::Kind::RunConfiguration);
        QCOMPARE(main.beforeLaunch[0].configuration, QStringLiteral("prepare"));
        QCOMPARE(main.beforeLaunch[1].kind, je::BeforeLaunchTask::Kind::ExternalCommand);
        QCOMPARE(main.beforeLaunch[1].name, QStringLiteral("lint"));
        QVERIFY(main.beforeLaunch[1].program.isEmpty());
    }

    void stepsFollowTheListAndNestedTasksComeFirst() {
        const QList<je::RunConfig> configs{
            config(QStringLiteral("A"), {commandTask(QStringLiteral("one"), {}), runTask(QStringLiteral("B")),
                                         commandTask(QStringLiteral("three"), {})}),
            config(QStringLiteral("B"), {commandTask(QStringLiteral("two"), {})}),
        };
        const je::BeforeLaunchPlan plan = je::planBeforeLaunch(configs[0], configs);
        QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
        QCOMPARE(plan.steps.size(), 4);
        QCOMPARE(plan.steps[0].task.program, QStringLiteral("one"));
        QCOMPARE(plan.steps[1].task.program, QStringLiteral("two"));
        QCOMPARE(plan.steps[1].owner, QStringLiteral("B"));
        QCOMPARE(plan.steps[2].kind, je::LaunchStep::Kind::Configuration);
        QCOMPARE(plan.steps[2].config.name, QStringLiteral("B"));
        QCOMPARE(plan.steps[3].task.program, QStringLiteral("three"));
        QCOMPARE(plan.steps[3].owner, QStringLiteral("A"));
    }

    void cyclesAndMissingConfigurationsAreRefused() {
        const QList<je::RunConfig> configs{
            config(QStringLiteral("A"), {runTask(QStringLiteral("B"))}),
            config(QStringLiteral("B"), {runTask(QStringLiteral("A"))}),
            config(QStringLiteral("C"), {runTask(QStringLiteral("missing"))}),
            config(QStringLiteral("D")),
        };
        QCOMPARE(je::beforeLaunchCycle(configs), (QStringList{"A", "B", "A"}));
        const je::BeforeLaunchPlan cycle = je::planBeforeLaunch(configs[0], configs);
        QVERIFY(cycle.steps.isEmpty());
        QVERIFY2(cycle.error.contains(QStringLiteral("A → B → A")), qPrintable(cycle.error));
        const je::BeforeLaunchPlan missing = je::planBeforeLaunch(configs[2], configs);
        QVERIFY(missing.error.contains(QStringLiteral("missing")));
        QVERIFY(je::planBeforeLaunch(configs[3], configs).steps.isEmpty());
        QVERIFY(je::beforeLaunchCycle({configs[2], configs[3]}).isEmpty());
        const je::RunConfig self = config(QStringLiteral("S"), {runTask(QStringLiteral("S"))});
        QCOMPARE(je::beforeLaunchCycle({self}), (QStringList{"S", "S"}));
    }

    void countsNestedTasksBeforeDescending() {
        QList<je::RunConfig> configs{config("end")};
        constexpr int limit = 64;
        for (int i = 0; i < limit; ++i) {
            configs.append(config(QString::number(i), {runTask(configs.last().name)}));
        }
        const auto exact = je::planBeforeLaunch(configs.last(), configs);
        QCOMPARE(exact.steps.size(), limit);
        QVERIFY(exact.error.isEmpty());
        const auto tooMany = je::planBeforeLaunch(config("extra", {runTask(configs.last().name)}), configs);
        QVERIFY(!tooMany.error.isEmpty());
        QVERIFY(tooMany.steps.isEmpty());
    }

    void externalCommandsNeverUseAShell() {
        QString error;
        auto task = commandTask(QStringLiteral("tool"), QStringLiteral("--flag \"two words\""));
        task.workingDirectory = QStringLiteral("sub");
        const je::RunCommand command = je::externalCommand(task, QStringLiteral("C:/p"), {}, &error);
        QCOMPARE(command.program, QStringLiteral("tool"));
        QCOMPARE(command.arguments, (QStringList{"--flag", "two words"}));
        QCOMPARE(command.workingDirectory, QStringLiteral("C:/p/sub"));
        for (const char* program : {"cmd.exe", "build.bat", "run.CMD", ""}) {
            error.clear();
            QVERIFY(je::externalCommand(commandTask(QString::fromLatin1(program), {}), {}, {}, &error).program.isEmpty());
            QVERIFY(!error.isEmpty());
        }
    }

    void aFailingStepStopsTheChain() {
        const QString python = testPython();
        if (python.isEmpty()) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir dir;
        const QString log = dir.filePath(QStringLiteral("log.txt"));
        const je::RunConfig main = config(QStringLiteral("main"), {appendMark(python, log, QStringLiteral("1")),
                                                                   commandTask(python, QStringLiteral("-c \"raise SystemExit(3)\"")),
                                                                   appendMark(python, log, QStringLiteral("3"))});
        je::BeforeLaunchChain chain(je::planBeforeLaunch(main, {main}).steps, dir.path());
        QSignalSpy finished(&chain, &je::BeforeLaunchChain::finished);
        chain.start();
        QVERIFY(chain.isActive());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QCOMPARE(finished[0][0].toBool(), false);
        QVERIFY2(finished[0][1].toString().contains(QStringLiteral("3")), qPrintable(finished[0][1].toString()));
        QCOMPARE(readLog(log), QStringLiteral("1"));
        QVERIFY(!chain.isActive());
    }

    void configurationStepsRunInOrder() {
        const QString python = testPython();
        if (python.isEmpty()) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir dir;
        const QString log = dir.filePath(QStringLiteral("log.txt"));
        QFile script(dir.filePath(QStringLiteral("B.py")));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write(QStringLiteral("open(r'%1', 'a').write('B')\n").arg(log).toUtf8());
        script.close();
        const QList<je::RunConfig> configs{
            config(QStringLiteral("A"), {appendMark(python, log, QStringLiteral("1")), runTask(QStringLiteral("B")),
                                         appendMark(python, log, QStringLiteral("3"))}),
            config(QStringLiteral("B"), {appendMark(python, log, QStringLiteral("2"))}),
        };
        je::BeforeLaunchChain chain(je::planBeforeLaunch(configs[0], configs).steps, dir.path());
        QStringList prepared;
        chain.setPrepare([&](const je::RunConfig& target, std::function<void(je::RunCommand)> done) {
            prepared.append(target.name);
            done(je::buildRunCommand(target, dir.path(), python, QProcessEnvironment::systemEnvironment()));
        });
        QSignalSpy finished(&chain, &je::BeforeLaunchChain::finished);
        chain.start();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QVERIFY2(finished[0][0].toBool(), qPrintable(finished[0][1].toString()));
        QCOMPARE(prepared, QStringList{"B"});
        QCOMPARE(readLog(log), QStringLiteral("12B3"));
    }

    void cancellingStopsTheRunningStep() {
        const QString python = testPython();
        if (python.isEmpty()) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir dir;
        const QString log = dir.filePath(QStringLiteral("log.txt"));
        const je::RunConfig main = config(QStringLiteral("main"), {commandTask(python, QStringLiteral("-c \"import time; time.sleep(60)\"")),
                                                                   appendMark(python, log, QStringLiteral("2"))});
        je::BeforeLaunchChain chain(je::planBeforeLaunch(main, {main}).steps, dir.path());
        QSignalSpy finished(&chain, &je::BeforeLaunchChain::finished);
        chain.start();
        chain.cancel();
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished[0][0].toBool(), false);
        chain.cancel();
        QCOMPARE(finished.size(), 1);
        QTest::qWait(kTimeoutMs / 100);
        QVERIFY(readLog(log).isEmpty());
    }

    void aPreparationFailureStopsTheChain() {
        const QList<je::RunConfig> configs{
            config(QStringLiteral("A"), {runTask(QStringLiteral("B"))}),
            config(QStringLiteral("B")),
        };
        je::BeforeLaunchChain chain(je::planBeforeLaunch(configs[0], configs).steps, {});
        chain.setPrepare([](const je::RunConfig&, std::function<void(je::RunCommand)> done) { done({}); });
        QSignalSpy finished(&chain, &je::BeforeLaunchChain::finished);
        chain.start();
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished[0][0].toBool(), false);
        QVERIFY(finished[0][1].toString().contains(QStringLiteral("\"B\"")));
    }
};

QTEST_GUILESS_MAIN(TestBeforeLaunch)
#include "test_before_launch.moc"
