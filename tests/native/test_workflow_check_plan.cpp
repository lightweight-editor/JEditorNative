#include "core/WorkflowCheckPlan.h"

#include <QCoreApplication>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QtTest>

namespace {

using Mode = je::WorkflowCheck::Mode;

void write(const QString& path, const QByteArray& data) {
    QSaveFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(data), data.size());
    QVERIFY(file.commit());
}

je::BeforeLaunchTask depends(const QString& name) {
    je::BeforeLaunchTask task;
    task.kind = je::BeforeLaunchTask::Kind::RunConfiguration;
    task.configuration = name;
    return task;
}

je::WorkflowCheckContext context(const QString& path) {
    je::RunConfig first;
    first.name = "prepare";
    first.target = "prepare.py";
    first.parameters = "--build --token private-value --password=secret-parameter";
    first.envFile = ".env";
    je::RunConfig tests;
    tests.name = "all";
    tests.kind = je::RunConfig::Kind::Pytest;
    tests.target = "test_order.py";
    tests.beforeLaunch = {depends(first.name)};
    tests.environment = "REGION=secret-region";
    tests.parameters = "-q";
    return {je::ProjectLayout(path), {first, tests}, QCoreApplication::applicationFilePath()};
}

je::WorkflowCheckPlan inspect(const je::WorkflowCheckContext& project, const je::WorkflowCheckBinding& binding = QString("all"),
                              Mode mode = Mode::Full) {
    const je::SequencePlan order{{"test_order.py::test_a", "test_order.py::test_b"}, 1};
    return je::prepareWorkflowCheck(project, binding, {"tests", mode, mode == Mode::Ordered ? order : je::SequencePlan{}}, false);
}

}  // namespace

class WorkflowCheckPlanTest final : public QObject {
    Q_OBJECT

private slots:
    void init() {
        QVERIFY(dir_.isValid());
        write(dir_.filePath("prepare.py"), "raise SystemExit(7)\n");
        write(dir_.filePath("test_order.py"), "def test_a(): pass\n");
        write(dir_.filePath(".env"), "ACCESS_TOKEN=secret-environment\n");
    }

    void readsOnlyLocalConfigurationAndRedactsValues() {
        auto project = context(dir_.path());
        const auto plan = inspect(project);
        QVERIFY2(plan.valid(), qPrintable(plan.error));
        QVERIFY(plan.pytest && plan.tests);
        QCOMPARE(plan.commands.size(), 2);
        QCOMPARE(plan.commands.at(0).environment.value("ACCESS_TOKEN"), QString("secret-environment"));
        QVERIFY(plan.commands.at(0).arguments.contains("private-value"));
        QVERIFY(plan.commands.at(1).arguments.contains("test_order.py"));
        QVERIFY(plan.preview.contains("ACCESS_TOKEN"));
        QVERIFY(plan.preview.contains("REGION"));
        QVERIFY(!plan.preview.contains("private-value"));
        QVERIFY(!plan.preview.contains("secret-"));
        QVERIFY(plan.preview.contains("--build"));
        QVERIFY(plan.preview.contains(".env"));
        QVERIFY(plan.preview.indexOf("prepare.py") < plan.preview.indexOf("test_order.py"));
        QVERIFY(plan.preview.contains(project.interpreter));
        QVERIFY(plan.preview.contains(dir_.path()));
        QVERIFY(plan.matches(inspect(project)));
        QVERIFY(!inspect(project, QString("tests")).valid());
        project.configs.prepend(project.configs.first());
        QVERIFY(!inspect(project).valid());
    }

    void aChangedChainRevokesAuthorization() {
        auto project = context(dir_.path());
        const auto original = inspect(project);
        QVERIFY(original.valid());
        write(dir_.filePath("test_order.py"), "def test_b(): pass\n");
        const auto changed = inspect(project);
        QVERIFY(!original.matches(changed));
        QCOMPARE(changed.configuration, original.configuration);
        write(dir_.filePath("prepare.py"), "raise SystemExit(0)\n");
        QVERIFY(changed.configuration != inspect(project).configuration);
        const auto prepared = inspect(project);
        write(dir_.filePath(".env"), "ACCESS_TOKEN=replaced\n");
        const auto env = inspect(project);
        QVERIFY(!prepared.matches(env));
        project.configs.first().parameters = "--other";
        QVERIFY(!env.matches(inspect(project)));
        project.configs.first().beforeLaunch = {depends("all")};
        QVERIFY(!inspect(project).valid());
        project.configs.first().beforeLaunch = {depends("missing")};
        QVERIFY(!inspect(project).valid());
    }

    void masksInlineSecretsAndOptionValuesThatLookLikeFlags() {
        auto project = context(dir_.path());
        project.configs.first().interpreterOptions = "-u";
        project.configs.first().parameters = "--token --secret-private-value --build --secret-inlinevalue -H \"Authorization: Bearer abc\" "
                                             "--auth hidden-auth --user=hidden-user -u hidden-short";
        const auto plan = inspect(project);
        QVERIFY2(plan.valid(), qPrintable(plan.error));
        QVERIFY(plan.preview.contains("prepare.py"));
        QVERIFY(!plan.preview.contains("private-value"));
        QVERIFY(!plan.preview.contains("inlinevalue"));
        QVERIFY(!plan.preview.contains("Bearer abc"));
        QVERIFY(!plan.preview.contains("hidden-"));
    }

    void moduleEntrypointsAreRecheckedWithoutImporting() {
        auto project = context(dir_.path());
        project.configs.first().kind = je::RunConfig::Kind::Module;
        project.configs.first().target = "prepare";
        const auto original = inspect(project);
        QVERIFY2(original.valid(), qPrintable(original.error));
        write(dir_.filePath("prepare.py"), "raise SystemExit(77)\n");
        QVERIFY(!original.matches(inspect(project)));
        QVERIFY(QDir(dir_.path()).mkpath("checks/prepare"));
        project.configs.first().target = "checks.prepare";
        write(dir_.filePath("checks/prepare/__main__.py"), "raise SystemExit(0)\n");
        const auto package = inspect(project);
        QVERIFY(package.valid());
        write(dir_.filePath("checks/__init__.py"), "raise RuntimeError('must not import')\n");
        const auto initChanged = inspect(project);
        QVERIFY(initChanged.valid());
        QVERIFY(!package.matches(initChanged));
        write(dir_.filePath("checks/prepare/__main__.py"), "raise SystemExit(1)\n");
        QVERIFY(!initChanged.matches(inspect(project)));
    }

    void moduleFilesStayTrackedThroughAProjectAlias() {
        QTemporaryDir links;
        QVERIFY(links.isValid());
        const auto alias = links.filePath("alias");
#ifdef Q_OS_WIN
        const auto python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFileInfo(python).isExecutable()) QSKIP("Python is needed for the junction fixture");
        QCOMPARE(QProcess::execute(python, {"-I", "-c", "import sys, _winapi; _winapi.CreateJunction(*sys.argv[1:])",
                                            QDir::toNativeSeparators(dir_.path()), QDir::toNativeSeparators(alias)}), 0);
#else
        QVERIFY(QFile::link(dir_.path(), alias));
#endif
        auto project = context(alias);
        project.configs.first().kind = je::RunConfig::Kind::Module;
        project.configs.first().target = "prepare";
        const auto original = inspect(project);
        QVERIFY2(original.valid(), qPrintable(original.error));
        write(dir_.filePath("prepare.py"), "raise SystemExit(35)\n");
        const auto changed = inspect(project);
        QVERIFY2(changed.valid(), qPrintable(changed.error));
        QVERIFY(!original.matches(changed));
    }

    void refusesInvalidOrPartialTests() {
        auto project = context(dir_.path());
        auto& tests = project.configs.last();
        for (const auto& extra : {"-k refund", "--lf", "--last-failed", "--deselect=x", "--collect-only", "-m slow",
                                 "test_order.py::test_a", "--junitxml=alien.xml", "@options.txt"}) {
            tests.parameters = extra;
            QVERIFY2(!inspect(project).valid(), extra);
        }
        tests.parameters.clear();
        tests.environment = "PYTEST_ADDOPTS=-k refund";
        QVERIFY(!inspect(project).valid());
        tests.environment.clear();
        tests.target = "test_order.py::test_a";
        QVERIFY(!inspect(project).valid());
        tests.target = "test_order.py";
        tests.kind = je::RunConfig::Kind::Unittest;
        QVERIFY(inspect(project).valid());
        QVERIFY(!inspect(project, QString("all"), Mode::Ordered).valid());
        QVERIFY(!inspect(project, QString("prepare")).valid());
        tests.kind = je::RunConfig::Kind::Script;
        tests.workingDirectory = "absent";
        QVERIFY(!inspect(project, QString("all"), Mode::Local).valid());
        tests.workingDirectory = "..";
        QVERIFY(!inspect(project, QString("all"), Mode::Local).valid());
    }

    void neverLaunchesOrBuildsAShellFromText() {
        auto project = context(dir_.path());
        je::BeforeLaunchTask task;
        task.program = project.interpreter;
        task.arguments = R"(--check "a & b" --token=private-value)";
        auto plan = inspect(project, task, Mode::Local);
        QVERIFY2(plan.valid(), qPrintable(plan.error));
        QCOMPARE(plan.commands.size(), 1);
        QCOMPARE(plan.commands.first().arguments, QStringList({"--check", "a & b", "--token=private-value"}));
        QVERIFY(!plan.preview.contains("private-value"));
        QVERIFY(!inspect(project, task, Mode::Full).valid());
        project.remote = true;
        QVERIFY(!inspect(project, task, Mode::Local).valid());
        project.remote = false;
        for (const auto& program : {"cmd", "pwsh.exe", "configure.bat", "bash", "ssh", "//server/tool"}) {
            task.program = program;
            QVERIFY(!inspect(project, task, Mode::Local).valid());
            project.configs.first().beforeLaunch = {task};
            QVERIFY(!inspect(project).valid());
        }
        std::atomic_bool cancelled{true};
        QVERIFY(!je::prepareWorkflowCheck(project, QString("all"), {"test", Mode::Full}, cancelled).valid());
    }

    void mapsOnlyNodesRecordedByLocalPytest() {
        const je::SequencePlan requested{{"a/t.py::test_a", "a/t.py::test_b", "a/t.py::test_a"}, 2};
        const QMap<QString, QString> local{{"a/t.py::test_a", "t.py::test_a"}, {"a/t.py::test_b", "t.py::test_b"}};
        const auto plan = je::matchWorkflowOrder(requested, local);
        QCOMPARE(plan.nodes, QStringList({"t.py::test_a", "t.py::test_b", "t.py::test_a"}));
        QCOMPARE(plan.target, 2);
        auto invalid = requested;
        invalid.nodes[0] = "a/t.py::test_c";
        QVERIFY(!je::matchWorkflowOrder(invalid, local).valid());
        invalid.nodes[0] = "--key=value";
        QVERIFY(!je::matchWorkflowOrder(invalid, local).valid());
    }

    void mappedTestFilesNeedASeparateVersionEvenWhenTheConfigurationDiscoversAllCases() {
        auto project = context(dir_.path());
        project.configs.last().target.clear();
        const je::WorkflowCheck task{"tests", Mode::Ordered, {{"test_order.py::test_a"}, 0}};
        const auto inspectOrder = [&] {
            return je::prepareWorkflowCheck(project, QString("all"), task, false, je::RunPreparationMode::Preview,
                                            task.order.nodes);
        };
        const auto original = inspectOrder();
        QVERIFY2(original.valid(), qPrintable(original.error));
        write(dir_.filePath("conftest.py"), "def fixture(): pass\n");
        const auto fixture = inspectOrder();
        QVERIFY(fixture.valid());
        QCOMPARE(fixture.configuration, original.configuration);
        QVERIFY(fixture.sources != original.sources);
        write(dir_.filePath("test_order.py"), "def test_a(): assert True\n");
        const auto edited = inspectOrder();
        QVERIFY(edited.valid());
        QVERIFY(edited.sources != fixture.sources);
        QVERIFY(QFile::remove(dir_.filePath("test_order.py")));
        QVERIFY(!inspectOrder().valid());
    }

private:
    QTemporaryDir dir_;
};

QTEST_GUILESS_MAIN(WorkflowCheckPlanTest)
#include "test_workflow_check_plan.moc"
