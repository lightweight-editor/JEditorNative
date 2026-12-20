#include "core/SystemNotifications.h"

#include <QtTest>

namespace {

using Kind = je::SystemEvent::Kind;

je::SystemEvent runEvent(const QString& name, int exitCode, int origin = 0) {
    je::SystemEvent event;
    event.kind = Kind::RunFinished;
    event.name = name;
    event.exitCode = exitCode;
    event.origin = origin;
    return event;
}

je::BackgroundTasks::Task makeTask(je::BackgroundTasks::Id id, const QString& title, bool cancelling = false) {
    je::BackgroundTasks::Task result{id, title};
    result.cancelling = cancelling;
    return result;
}

}  // namespace

class TestSystemNotifications : public QObject {
    Q_OBJECT

private slots:
    void describesRunsWithTheirExitCode() {
        const auto ok = je::describeEvent(runEvent("main", 0));
        QCOMPARE(ok.title, QString("Run main"));
        QCOMPARE(ok.message, QString("Process finished with exit code 0"));
        QVERIFY(!ok.warning);
        QVERIFY(je::describeEvent(runEvent("main", 2)).warning);

        auto stopped = runEvent("main", 1);
        stopped.stopped = true;
        QCOMPARE(je::describeEvent(stopped).message, QString("Process stopped"));
    }

    void describesTestsWithCountsOrTheirSummary() {
        je::SystemEvent tests;
        tests.kind = Kind::TestsFinished;
        tests.name = "tests";
        tests.passed = 7;
        tests.failed = 2;
        const auto counted = je::describeEvent(tests);
        QCOMPARE(counted.title, QString("Test tests"));
        QCOMPARE(counted.message, QString("7 passed, 2 failed"));
        QVERIFY(counted.warning);

        tests.failed = 0;
        QVERIFY(!je::describeEvent(tests).warning);

        tests.passed = 0;
        tests.detail = "Stopped";
        QCOMPARE(je::describeEvent(tests).message, QString("Stopped"));
    }

    void describesTasksAndTheDebugger() {
        je::SystemEvent job;
        job.kind = Kind::TaskFinished;
        job.name = "Indexing";
        job.durationMs = 12400;
        QCOMPARE(je::describeEvent(job).message, QString("Finished after 12 s"));
        job.kind = Kind::TaskCancelled;
        QVERIFY(je::describeEvent(job).warning);

        je::SystemEvent paused;
        paused.kind = Kind::DebuggerPaused;
        paused.name = "app.py";
        paused.line = 9;
        QCOMPARE(je::describeEvent(paused).message, QString("app.py:10"));
    }

    void firstEventShowsAtOnceThenWaitsForTheInterval() {
        je::NotificationThrottle throttle(3000);
        QCOMPARE(throttle.add(runEvent("a", 0), 1000), qint64(0));
        const auto first = throttle.take(1000);
        QVERIFY(first.has_value());
        QCOMPARE(first->count, qsizetype(1));

        QCOMPARE(throttle.add(runEvent("b", 0), 2000), qint64(2000));
        QVERIFY(!throttle.take(3999).has_value());
        QVERIFY(throttle.hasPending());
        QVERIFY(throttle.take(4000).has_value());
        QVERIFY(!throttle.hasPending());
        QVERIFY(!throttle.take(9000).has_value());
    }

    void coalescesEventsArrivingWithinTheInterval() {
        je::NotificationThrottle throttle(3000);
        throttle.add(runEvent("first", 0), 0);
        QVERIFY(throttle.take(0).has_value());
        for (int i = 0; i < 6; ++i) {
            throttle.add(runEvent(QString("run%1").arg(i), i == 2 ? 1 : 0, i), 500 + i);
        }
        const auto merged = throttle.take(3000);
        QVERIFY(merged.has_value());
        QCOMPARE(merged->count, qsizetype(6));
        QCOMPARE(merged->title, QString("6 events"));
        QVERIFY(merged->warning);
        QCOMPARE(merged->origin, 5);
        const QStringList lines = merged->message.split('\n');
        QCOMPARE(lines.size(), qsizetype(je::NotificationThrottle::kMaxLines + 1));
        QCOMPARE(lines.first(), QString("Run run0: Process finished with exit code 0"));
        QCOMPARE(lines.last(), QString("…and 2 more"));
    }

    void reportsOnlyLongTasksThatEnded() {
        je::LongTaskTracker tracker(10000);
        QVERIFY(tracker.update({makeTask(1, "Indexing"), makeTask(2, "Quick")}, 0).isEmpty());
        QVERIFY(tracker.update({makeTask(1, "Indexing")}, 500).isEmpty());
        QVERIFY(tracker.update({makeTask(1, "Indexing", true)}, 9000).isEmpty());
        const auto ended = tracker.update({}, 11000);
        QCOMPARE(ended.size(), qsizetype(1));
        QCOMPARE(ended.first().kind, Kind::TaskCancelled);
        QCOMPARE(ended.first().name, QString("Indexing"));
        QCOMPARE(ended.first().durationMs, qint64(11000));
    }

    void coveredTasksAreSkippedOnlyOnce() {
        je::LongTaskTracker tracker(10000);
        tracker.update({makeTask(1, "Run main"), makeTask(2, "Run main")}, 0);
        tracker.update({makeTask(2, "Run main")}, 1000);
        tracker.cover("Run main");
        QVERIFY(tracker.update({makeTask(2, "Run main")}, 20000).isEmpty());
        const auto ended = tracker.update({}, 30000);
        QCOMPARE(ended.size(), qsizetype(1));
        QCOMPARE(ended.first().kind, Kind::TaskFinished);
    }

    void recentProjectsPutPinnedFirstWithoutDuplicates() {
        const QStringList pinned{"C:/b", "C:/x"};
        const QStringList recent{"C:/a", "C:/b", "", "C:/c", "C:/d"};
        QCOMPARE(je::trayRecentProjects(pinned, recent, 10), QStringList({"C:/b", "C:/x", "C:/a", "C:/c", "C:/d"}));
        QCOMPARE(je::trayRecentProjects(pinned, recent, 3), QStringList({"C:/b", "C:/x", "C:/a"}));
        QVERIFY(je::trayRecentProjects({}, {}, 10).isEmpty());
    }

    void toolTipNamesProjectsAndRunningProcesses() {
        QCOMPARE(je::trayToolTip({}, 0), QString("JEditor Native"));
        QCOMPARE(je::trayToolTip({"demo", "", "demo", "web"}, 2),
                 QString("JEditor Native\ndemo, web\nRunning processes: 2"));
        const QString longTip = je::trayToolTip({QString(200, 'p')}, 0);
        QCOMPARE(longTip.size(), qsizetype(127));
        QVERIFY(longTip.endsWith(QChar(char16_t{0x2026})));
    }
};

QTEST_GUILESS_MAIN(TestSystemNotifications)
#include "test_system_notifications.moc"
