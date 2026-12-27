// 命令列要求的解析，以及交給已開著的視窗 / Parsing what the command line asks for, and handing it to a window already open.
#include "core/LaunchRequest.h"

#include <QDir>
#include <QFile>
#include <QFileSystemWatcher>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtConcurrentRun>
#include <QtTest>

class TestLaunchRequest : public QObject {
    Q_OBJECT

    QTemporaryDir dir_;

    QString path(const QString& name) const { return QDir(QDir::cleanPath(dir_.path())).filePath(name); }

private slots:
    void initTestCase() {
        QVERIFY(QDir().mkpath(path("project/inner")) && QDir().mkpath(path("project/.git")) && QDir().mkpath(path("other")));
        QFile file(path("project/a b.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }

    void argumentsAreUnderstood() {
        using je::LaunchRequest;
        const QString project = path("project");
        const auto parse = [](const QStringList& arguments, const QString& folder) { return je::parseLaunchArguments(arguments, folder); };
        QCOMPARE(parse({}, project), LaunchRequest());
        QCOMPARE(parse({"."}, project), (LaunchRequest{project, 0, false}));
        QCOMPARE(parse({"a b.py"}, project), (LaunchRequest{path("project/a b.py"), 0, false}));
        QCOMPARE(parse({"a b.py:12"}, project), (LaunchRequest{path("project/a b.py"), 12, false}));
        QCOMPARE(parse({path("project/a b.py") + ":12:3"}, dir_.path()), (LaunchRequest{path("project/a b.py"), 12, false}));
        QCOMPARE(parse({"missing.py:12"}, project), LaunchRequest());
        // 沒給資料夾時審查目前所在的專案 / With no folder, review the project the shell is in.
        QCOMPARE(parse({"--review"}, path("project/inner")), (LaunchRequest{project, 0, true}));
        QCOMPARE(parse({"--review", project}, dir_.path()), (LaunchRequest{project, 0, true}));
        QCOMPARE(parse({project, "--review"}, dir_.path()), (LaunchRequest{project, 0, true}));
        const LaunchRequest hidden = parse({"--background", project}, dir_.path());
        QVERIFY(hidden.background && !hidden.review);
        QCOMPARE(hidden.path, project);
    }

    void requestsSurviveTheTrip() {
        const je::LaunchRequest request{path("project"), 7, true};
        QCOMPARE(je::readLaunchRequest(je::serializeLaunchRequest(request)), std::optional(request));
        je::LaunchRequest pipe{path("project")};
        pipe.mcpPipe = je::newMcpPipeName();
        QCOMPARE(je::readLaunchRequest(je::serializeLaunchRequest(pipe)), std::optional(pipe));
        const je::LaunchRequest agent{.path = path("project"), .terminal = "12-3"};
        QCOMPARE(je::readLaunchRequest(je::serializeLaunchRequest(agent)), std::optional(agent));
        const je::LaunchRequest pending{.path = path("project"), .terminal = "12-3", .turn = "12-3@123456"};
        QCOMPARE(je::readLaunchRequest(je::serializeLaunchRequest(pending)), std::optional(pending));
        // 別的管道名稱一律不接 / Any other pipe name is refused.
        pipe.mcpPipe = QStringLiteral("someone-elses-pipe");
        QVERIFY(!je::readLaunchRequest(je::serializeLaunchRequest(pipe)).has_value());
        QVERIFY(!je::readLaunchRequest("{\"path\":\"relative\"}").has_value());
        QVERIFY(!je::readLaunchRequest("not json").has_value());
    }

    void theOpenWindowTakesTheRequest() {
        const QString store = path("instances");
        const je::LaunchRequest request{path("project/a b.py"), 3, false};
        const auto handOver = [&store](const je::LaunchRequest& what, int timeoutMs = je::ProjectInstance::kHandOverMs) {
            QFuture<bool> taken = QtConcurrent::run([=] { return je::ProjectInstance::handOver(store, what, timeoutMs); });
            (void)QTest::qWaitFor([&taken] { return taken.isFinished(); }, 10000);
            return taken.isFinished() && taken.result();
        };
        QVERIFY(!handOver(request));
        QFileSystemWatcher watcher;
        je::ProjectInstance window(store, &watcher);
        QSignalSpy requested(&window, &je::ProjectInstance::requested);
        window.claim(path("project"));
        QVERIFY(window.isClaimed());
        QElapsedTimer timer;
        timer.start();
        QVERIFY(handOver(request));
        qInfo("handed over in %lld ms", timer.elapsed());
        QCOMPARE(requested.size(), 1);
        QCOMPARE(requested[0][0].value<je::LaunchRequest>(), request);
        QVERIFY(!handOver({path("other"), 0, true}));
        // 同一個專案的第二個視窗不搶；裡面的專案優先 / A second window of the project does not take over, and an inner project wins.
        je::ProjectInstance second(store, &watcher);
        second.claim(path("project"));
        QVERIFY(!second.isClaimed());
        second.claim(path("project/inner"));
        QSignalSpy inner(&second, &je::ProjectInstance::requested);
        QVERIFY(handOver({path("project/inner"), 0, true}));
        QCOMPARE(inner.size(), 1);
        QCOMPARE(requested.size(), 1);
        window.claim({});
        QVERIFY(!handOver(request));
        QVERIFY(handOver({path("project/inner"), 0, true}));
    }

    void anotherWorktreeBelowTheProjectIsNotTheProject() {
        const QString store = path("worktrees");
        QVERIFY(QDir().mkpath(path("project/.trees/one/pkg")) && QDir().mkpath(path("project/vendor/lib")));
        const auto link = [this](const QString& folder, const QByteArray& target) {
            QFile file(path(folder + "/.git"));
            return file.open(QIODevice::WriteOnly) && file.write("gitdir: " + target) > 0;
        };
        QVERIFY(link("project/.trees/one", "../../.git/worktrees/one"));
        QVERIFY(link("project/vendor/lib", "../../.git/modules/lib"));
        QFileSystemWatcher watcher;
        je::ProjectInstance window(store, &watcher);
        window.claim(path("project"));
        QVERIFY(!je::ProjectInstance::handOver(store, {path("project/.trees/one/pkg")}, 0));
        // 子模組屬於開著的專案 / A submodule belongs to the open project.
        QFuture<bool> taken = QtConcurrent::run([=, this] { return je::ProjectInstance::handOver(store, {path("project/vendor/lib")}); });
        QTRY_VERIFY(taken.isFinished());
        QVERIFY(taken.result());
    }

    void theWatcherMayGoFirst() {
        auto watcher = std::make_unique<QFileSystemWatcher>();
        je::ProjectInstance window(path("order"), watcher.get());
        window.claim(path("project"));
        watcher.reset();
        window.claim({});
        QVERIFY(!window.isClaimed());
    }

    void onlyLiveWindowRegistrationsAreListed() {
        const QString store = path("readers");
        const QString root = path("project");
        QFileSystemWatcher watcher;
        je::ProjectInstance window(store, &watcher);
        window.claim(root);
        QVERIFY(window.isClaimed());
        QSignalSpy requests(&window, &je::ProjectInstance::requested);
        QCOMPARE(je::ProjectInstance::openProjects(store), QStringList{root});
        QCOMPARE(requests.size(), 0);
        const auto folders = QDir(store).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(folders.size(), 1);
        const auto record = QDir(store).filePath(folders.first());
        QFile lock(record + "/window.lock");
        QVERIFY(lock.open(QIODevice::ReadOnly));
        const auto contents = lock.readAll();
        lock.close();
        window.claim({});
        QVERIFY(je::ProjectInstance::openProjects(store).isEmpty());

        // 模擬上一次非正常關閉留下的紀錄，編號已重用。
        // An old registration left by a crashed process whose PID was reused.
        QVERIFY(QDir().mkpath(record));
        QFile project(record + "/project");
        QVERIFY(project.open(QIODevice::WriteOnly));
        QCOMPARE(project.write(root.toUtf8()), root.toUtf8().size());
        project.close();
        QVERIFY(lock.open(QIODevice::WriteOnly));
        QCOMPARE(lock.write(contents), contents.size());
        QVERIFY(lock.flush());
        QVERIFY(lock.setFileTime(QDateTime::currentDateTimeUtc().addDays(-1), QFile::FileModificationTime));
        lock.close();
        QVERIFY(je::ProjectInstance::openProjects(store).isEmpty());
        QVERIFY(lock.exists() && project.exists());
        QCOMPARE(requests.size(), 0);
    }

    void aWindowThatDoesNotAnswerIsNotWaitedForForever() {
        const QString store = path("stuck");
        QFileSystemWatcher watcher;
        je::ProjectInstance window(store, &watcher);
        window.claim(path("project"));
        watcher.removePaths(watcher.directories());
        QVERIFY(!je::ProjectInstance::handOver(store, {path("project"), 0, true}, 100));
        const QStringList left = QDir(store + '/' + QDir(store).entryList(QDir::Dirs | QDir::NoDotAndDotDot).first()).entryList({"*.json"}, QDir::Files);
        QVERIFY(left.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestLaunchRequest)
#include "test_launch_request.moc"
