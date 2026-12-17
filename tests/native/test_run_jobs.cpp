#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "ui/PlotsPanel.h"
#include "ui/RunJobs.h"

#include <QFileInfo>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QtTest>

namespace {

je::RunPreparation example(const QString& root) {
    je::RunPreparation request;
    request.config.name = "example";
    request.config.target = "example.py";
    request.config.interpreter = "python";
    request.layout = je::ProjectLayout(root);
    return request;
}

}  // namespace

class TestRunJobs : public QObject {
    Q_OBJECT

private slots:
    void parallelRunsShareAnInitializedBackendAndRespectManualSettings() {
        QTemporaryDir project;
        je::PlotsPanel plots;
        je::FileIndex index;
        auto request = example(project.path());
        const auto setup = plots.setup();
        auto started = std::make_shared<QSemaphore>();
        auto release = std::make_shared<QSemaphore>();
        auto workerOnly = std::make_shared<std::atomic_bool>(true);
        request.setupPlots = [=, gui = QThread::currentThread()](QProcessEnvironment& env) {
            if (gui == QThread::currentThread()) {
                workerOnly->store(false);
                return QString();
            }
            started->release();
            release->tryAcquire(1, 5000);
            env.remove("MPLBACKEND");
            return setup(env);
        };
        QList<je::PreparedRun> runs;
        QObject owner;
        for (int i = 0; i < 2; ++i) {
            je::prepareRun(&owner, &index, request, [&](je::PreparedRun run) { runs.append(std::move(run)); });
        }
        QVERIFY(runs.isEmpty());
        QTRY_COMPARE(started->available(), 2);
        release->release(2);
        QTRY_COMPARE(runs.size(), 2);
        QVERIFY(workerOnly->load());
        QCOMPARE(runs.first().plotFolder, runs.last().plotFolder);
        QVERIFY(!runs.first().plotFolder.isEmpty());
        QVERIFY(QFileInfo(runs.first().plotFolder).isDir());
        const auto& env = runs.first().command.environment;
        QCOMPARE(env.value("MPLBACKEND"), "module://jeditor_plots_backend");
        QVERIFY(QFileInfo::exists(runs.first().plotFolder + "/../jeditor_plots_backend.py"));
        QProcessEnvironment custom;
        custom.insert("MPLBACKEND", "Agg");
        QVERIFY(setup(custom).isEmpty());
        QCOMPARE(custom.value("MPLBACKEND"), "Agg");
        QVERIFY(!custom.contains("JEDITOR_PLOTS_DIR"));
    }

    void cancellationAndProjectSwitchInvalidateWorkBeforeTheLaunch() {
        auto& tasks = je::BackgroundTasks::instance();
        for (bool switchProjects : {true, false}) {
            QTemporaryDir project;
            je::FileIndex index;
            auto request = example(project.path());
            auto hold = std::make_shared<QSemaphore>();
            auto started = std::make_shared<QSemaphore>();
            request.setupPlots = [started, hold](QProcessEnvironment&) {
                started->release();
                hold->tryAcquire(1, 5000);
                return QString();
            };
            bool launched = false;
            QObject owner;
            je::prepareRun(&owner, &index, request, [&](je::PreparedRun) { launched = true; });
            QTRY_COMPARE(started->available(), 1);
            QCOMPARE(tasks.active().size(), 1);
            if (switchProjects) {
                index.rebuild(project.path());
                index.rebuild(QString());
            } else {
                tasks.cancel(tasks.active().first().id);
            }
            hold->release();
            QTRY_VERIFY(tasks.active().isEmpty());
            QVERIFY(!launched);
        }
    }

    void environmentErrorsPreventLaunchingBothPythonAndShellScripts() {
        QTemporaryDir project;
        je::FileIndex index;
        for (auto kind : {je::RunConfig::Kind::Script, je::RunConfig::Kind::Shell}) {
            auto request = example(project.path());
            request.config.kind = kind;
            request.config.envFile = "missing.env";
            std::optional<je::PreparedRun> result;
            QObject owner;
            je::prepareRun(&owner, &index, request, [&](je::PreparedRun run) { result = std::move(run); });
            QTRY_VERIFY(result.has_value());
            QVERIFY(!result->error.isEmpty());
            QVERIFY(result->command.program.isEmpty());
        }
    }
};

QTEST_MAIN(TestRunJobs)
#include "test_run_jobs.moc"
