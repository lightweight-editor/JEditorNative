#include "core/BackgroundTasks.h"
#include "core/ProfileSession.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

namespace {

using Session = je::ProfileSession;
using Mode = Session::Mode;
using State = Session::State;
constexpr int kTimeoutMs = 30000;
constexpr int kTickMs = 10;

void write(const QTemporaryDir& dir, const QByteArray& source) {
    QFile file(dir.filePath("demo.py"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(source), source.size());
}

QByteArray attempts(const QTemporaryDir& dir) {
    QFile marker(dir.filePath("runs"));
    return marker.open(QIODevice::ReadOnly) ? marker.readAll() : QByteArray();
}

}  // namespace

class TestProfileSession : public QObject {
    Q_OBJECT

private slots:
    void summarizeEvenAndOddSamples() {
        const auto even = je::benchmarkStats({3., 1., 4., 2.});
        QCOMPARE(even.mean, 2.5);
        QCOMPARE(even.minimum, 1.0);
        QCOMPARE(even.maximum, 4.0);
        QCOMPARE(even.median, 2.5);
        const auto odd = je::benchmarkStats({7., 2., 3.});
        QCOMPARE(odd.median, 3.0);
        QCOMPARE(odd.mean, 4.0);
    }

    void rejectInvalidRunCounts() {
        QTemporaryDir dir;
        for (const auto count : {0, 1, je::kMaxBenchmarkRuns + 1}) {
            Session session(Mode::Benchmark, count);
            session.start({}, {"python", {"-V"}}, dir.path());
            QCOMPARE(session.state(), State::Failed);
        }
        Session single(Mode::Profile, 2);
        single.start({}, {"python", {"-V"}}, dir.path());
        QCOMPARE(single.state(), State::Failed);
        QVERIFY(je::BackgroundTasks::instance().active().isEmpty());
    }

    void profilerChoiceAppliesOnlyBeforeStart() {
        QTemporaryDir dir;
        Session session(Mode::Benchmark, 0);
        QCOMPARE(session.profiler(), je::ProfilerKind::CProfile);
        session.setProfiler(je::ProfilerKind::YappiWall);
        QCOMPARE(session.profiler(), je::ProfilerKind::YappiWall);
        session.start({}, {"python", {"-V"}}, dir.path());
        QCOMPARE(session.state(), State::Failed);
        session.setProfiler(je::ProfilerKind::Pyinstrument);
        QCOMPARE(session.profiler(), je::ProfilerKind::YappiWall);
    }

    void readOneProfileAndPassConsoleInput() {
        QTemporaryDir dir;
        write(dir, "print('ready')\nassert input() == 'yes'\ndef task(): pass\ntask()\n");
        Session session(Mode::Profile, 1);
        QList<State> states;
        connect(&session, &Session::changed, this, [&] { states.append(session.state()); });
        connect(&session, &Session::received, this, [&](const QList<je::ConsoleSpan>&, bool) {
            session.sendInput("yes");
        });
        start(dir, session);
        if (session.state() == State::Idle) {
            return;
        }
        QTRY_VERIFY_WITH_TIMEOUT(!session.active(), kTimeoutMs);
        QVERIFY2(session.state() == State::Finished, qPrintable(session.error()));
        QVERIFY(states.contains(State::Preparing));
        QVERIFY(states.contains(State::Running));
        QVERIFY(states.contains(State::Reading));
        QVERIFY(!session.report().functions.isEmpty());
        QVERIFY(je::BackgroundTasks::instance().active().isEmpty());
    }

    void benchmarkUsesFreshProcessesAndNeverRerunsItself() {
        QTemporaryDir dir;
        write(dir, "with open('runs', 'a') as f: f.write('x')\n"
                   "import sys, time\nassert 'cProfile' not in sys.modules\ntime.sleep(0.05)\n");
        Session session(Mode::Benchmark, 3);
        QTimer timer;
        QSignalSpy ticks(&timer, &QTimer::timeout);
        timer.start(kTickMs);
        start(dir, session);
        if (session.state() == State::Idle) {
            return;
        }
        start(dir, session);
        QTRY_VERIFY_WITH_TIMEOUT(!session.active(), kTimeoutMs);
        QVERIFY2(session.state() == State::Finished, qPrintable(session.error()));
        QCOMPARE(session.samples().size(), 3);
        QVERIFY(je::benchmarkStats(session.samples()).minimum >= 0.04);
        start(dir, session);
        QCOMPARE(session.state(), State::Finished);
        QCOMPARE(attempts(dir), "xxx");
        QVERIFY(ticks.count() > 2);
        QVERIFY(je::BackgroundTasks::instance().active().isEmpty());
    }

    void stopOnFailureOrEarlyCancellation() {
        QTemporaryDir dir;
        write(dir, "with open('runs', 'a') as f: f.write('x')\nraise SystemExit(7)\n");
        Session profile(Mode::Profile, 1);
        start(dir, profile);
        if (profile.state() == State::Idle) {
            return;
        }
        profile.cancel();
        QCOMPARE(profile.state(), State::Cancelled);
        Session benchmark(Mode::Benchmark, 4);
        start(dir, benchmark);
        QTRY_VERIFY_WITH_TIMEOUT(!benchmark.active(), kTimeoutMs);
        QCOMPARE(benchmark.state(), State::Failed);
        QVERIFY(benchmark.error().contains("7"));
        QVERIFY(benchmark.samples().isEmpty());
        QCOMPARE(attempts(dir), "x");
        QVERIFY(je::BackgroundTasks::instance().active().isEmpty());
    }

    void cancellingOneJobLeavesTheOtherRunning() {
        QTemporaryDir slowDir, fastDir;
        write(slowDir, "with open('runs', 'a') as f: f.write('x')\nimport time\ntime.sleep(20)\n");
        write(fastDir, "print(42)\n");
        Session slow(Mode::Benchmark, 3), fast(Mode::Profile, 1);
        start(slowDir, slow);
        if (slow.state() == State::Idle) {
            return;
        }
        auto& tasks = je::BackgroundTasks::instance();
        const auto jobs = tasks.active();
        QCOMPARE(jobs.size(), 1);
        start(fastDir, fast);
        QCOMPARE(tasks.active().size(), 2);
        QTRY_COMPARE_WITH_TIMEOUT(attempts(slowDir), "x", kTimeoutMs);
        tasks.cancel(jobs[0].id);
        QCOMPARE(slow.state(), State::Cancelled);
        QTRY_VERIFY_WITH_TIMEOUT(!fast.active(), kTimeoutMs);
        QVERIFY2(fast.state() == State::Finished, qPrintable(fast.error()));
        QCOMPARE(attempts(slowDir), "x");
        QVERIFY(slow.samples().isEmpty());
        QVERIFY(tasks.active().isEmpty());
    }

    void profileCanBeCancelledWhileReading() {
        QTemporaryDir dir;
        write(dir, "print('finished')\n");
        Session session(Mode::Profile, 1);
        connect(&session, &Session::changed, this, [&] {
            if (session.state() == State::Reading) {
                session.cancel();
            }
        });
        start(dir, session);
        if (session.state() == State::Idle) {
            return;
        }
        QTRY_VERIFY_WITH_TIMEOUT(!session.active(), kTimeoutMs);
        QCOMPARE(session.state(), State::Cancelled);
        QVERIFY(session.report().functions.isEmpty());
        QVERIFY(je::BackgroundTasks::instance().active().isEmpty());
    }

    void clockStopsBeforeGuiDrainsOutput() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir dir;
        write(dir, "print('x' * 60000)\n");
        const auto config = je::configForFile(dir.filePath("demo.py"));
        auto command = je::buildRunCommand(config, dir.path(), python, QProcessEnvironment::systemEnvironment());
        je::ConsoleProcess process(command, this);
        QSignalSpy finished(&process, &je::ConsoleProcess::finished);
        // 故意不派送 GUI 事件，確認計時已獨立完成。
        // Temporarily starve GUI event delivery. The worker clock must still stop.
        QDeadlineTimer deadline(kTimeoutMs);
        while (process.elapsedNanoseconds() < 0 && !deadline.hasExpired()) {
            QTest::qSleep(kTickMs);
        }
        const auto elapsed = process.elapsedNanoseconds();
        QVERIFY(elapsed > 0);
        QVERIFY(finished.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, kTimeoutMs);
        QCOMPARE(process.elapsedNanoseconds(), elapsed);
    }

    void deletingSessionRetiresJob() {
        QTemporaryDir dir;
        write(dir, "raise SystemExit(1)\n");
        {
            Session session(Mode::Profile, 1);
            start(dir, session);
            if (session.state() == State::Idle) {
                return;
            }
            QCOMPARE(je::BackgroundTasks::instance().active().size(), 1);
        }
        QVERIFY(je::BackgroundTasks::instance().active().isEmpty());
    }

private:
    void start(const QTemporaryDir& dir, Session& session) {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        const auto config = je::configForFile(dir.filePath("demo.py"));
        auto command = je::buildRunCommand(config, dir.path(), python, QProcessEnvironment::systemEnvironment());
        session.start(config, std::move(command), dir.path());
    }
};

QTEST_GUILESS_MAIN(TestProfileSession)
#include "test_profile_session.moc"
