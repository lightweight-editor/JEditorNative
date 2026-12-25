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
    }

    void requestsSurviveTheTrip() {
        const je::LaunchRequest request{path("project"), 7, true};
        QCOMPARE(je::readLaunchRequest(je::serializeLaunchRequest(request)), std::optional(request));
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

    void theWatcherMayGoFirst() {
        auto watcher = std::make_unique<QFileSystemWatcher>();
        je::ProjectInstance window(path("order"), watcher.get());
        window.claim(path("project"));
        watcher.reset();
        window.claim({});
        QVERIFY(!window.isClaimed());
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
