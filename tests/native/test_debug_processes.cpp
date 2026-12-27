// 用真正的 debugpy 測多程序偵錯、附加到執行中的程式、函式中斷點、跳到某一行與 Just My Code。
// Real debugpy sessions: several processes, attaching to a running program, function breakpoints, jumping to a line and
// Just My Code. Skipped when the test interpreter cannot import debugpy.
#include "core/BreakpointStore.h"
#include "ui/DebugPanel.h"
#include "ui/DebugSession.h"

#include <QComboBox>
#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 60000;
constexpr int kProbeTimeoutMs = 30000;
constexpr int kChildLine = 4;

const char* const kWorkers =
    "import multiprocessing\n"
    "\n"
    "\n"
    "def work(queue, number):\n"
    "    value = number * 2\n"
    "    print('child says', number)\n"
    "    queue.put(value)\n"
    "\n"
    "\n"
    "if __name__ == '__main__':\n"
    "    queue = multiprocessing.Queue()\n"
    "    children = [multiprocessing.Process(target=work, args=(queue, number)) for number in (1, 2)]\n"
    "    for child in children:\n"
    "        child.start()\n"
    "    print('sum', queue.get() + queue.get())\n"
    "    for child in children:\n"
    "        child.join()\n";

const char* const kSteps =
    "import json\n"
    "\n"
    "\n"
    "def count():\n"
    "    total = 1\n"
    "    total += 10\n"
    "    total += 100\n"
    "    return total\n"
    "\n"
    "\n"
    "print('total', count())\n"
    "print(json.dumps([1]))\n";

}  // namespace

class TestDebugProcesses : public QObject {
    Q_OBJECT

private:
    QTemporaryDir dir_;
    QString python_;

    template <typename Predicate>
    static bool waitUntil(Predicate predicate) {
        return QTest::qWaitFor(predicate, kTimeoutMs);
    }

    QString write(const QString& name, const char* text) {
        QFile file(dir_.filePath(name));
        return file.open(QIODevice::WriteOnly) && file.write(text) > 0 ? file.fileName() : QString();
    }

    /// 一次偵錯，記下輸出與結束 / One debug session with its output and end.
    struct Run {
        je::BreakpointStore breakpoints;
        je::DebugSession session{&breakpoints};
        QSignalSpy finished{&session, &je::DebugSession::finished};
        QSignalSpy reached{&session, &je::DebugSession::locationReached};
        QString output;

        Run() {
            connect(&session, &je::DebugSession::output, &session, [this](const QString& text) { output += text; });
        }
        bool pausedWithFrames() const { return session.isPaused() && !session.frames().isEmpty(); }
    };

    je::DebugLaunch launch(const QString& script) const {
        je::DebugLaunch launch;
        launch.python = python_;
        launch.program = script;
        launch.workingDirectory = dir_.path();
        return launch;
    }

private slots:
    void initTestCase() {
        python_ = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python_.isEmpty() || !QFile::exists(python_)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QProcess probe;
        probe.start(python_, {"-c", "import debugpy"});
        if (!probe.waitForFinished(kProbeTimeoutMs) || probe.exitCode() != 0) {
            QSKIP("debugpy is not installed for the test interpreter");
        }
        QVERIFY(dir_.isValid());
    }

    void breakpointsStopInEveryChild() {
        const QString script = write("workers.py", kWorkers);
        Run run;
        je::DebugPanel panel(&run.session);
        run.breakpoints.toggle(script, kChildLine);
        QVERIFY(run.session.start(launch(script)));
        QVERIFY2(waitUntil([&] { return run.pausedWithFrames() && run.session.threads().size() == 2; }),
                 qPrintable(run.output + run.session.errorOutput()));
        const qint64 first = run.session.currentProcess();
        QVERIFY(first > 0);
        QCOMPARE(run.session.frames().first().name, QString("work"));
        QCOMPARE(run.session.frames().first().line, kChildLine);

        // 選另一個程序的執行緒會顯示它的框架與變數 / Choosing the other process's thread shows its frames and values.
        auto* threads = panel.findChild<QComboBox*>();
        QCOMPARE(threads->count(), 2);
        const int other = 1 - threads->currentIndex();
        threads->setCurrentIndex(other);
        emit threads->activated(other);
        QVERIFY(run.session.currentProcess() != first);
        QVERIFY(waitUntil([&] { return run.pausedWithFrames(); }));
        QString number;
        run.session.evaluate("number", &panel, [&number](bool, const QString& value) { number = value; });
        QVERIFY(waitUntil([&] { return !number.isEmpty(); }));
        QVERIFY(number == "1" || number == "2");

        // 繼續一個之後，自動換到還停著的那一個 / After one continues, the one still paused comes on screen.
        run.session.resume();
        QVERIFY(waitUntil([&] { return run.pausedWithFrames() && run.session.currentProcess() == first; }));
        run.session.resume();
        QVERIFY2(waitUntil([&] { return !run.finished.isEmpty(); }), qPrintable(run.output));
        QVERIFY2(run.output.contains("sum 6"), qPrintable(run.output));
        QCOMPARE(run.output.count("child says 1"), 1);
        QCOMPARE(run.finished.first().first().toBool(), false);
    }

    void childrenRunFreelyWhenNotDebugged() {
        const QString script = write("workers.py", kWorkers);
        Run run;
        run.breakpoints.toggle(script, kChildLine);
        je::DebugLaunch only = launch(script);
        only.childProcesses = false;
        QVERIFY(run.session.start(only));
        QVERIFY2(waitUntil([&] { return !run.finished.isEmpty(); }), qPrintable(run.output));
        QVERIFY(run.reached.isEmpty());
        QVERIFY2(run.output.contains("sum 6"), qPrintable(run.output));
    }

    void stoppingEndsTheChildrenToo() {
        const QString script = write("workers.py", kWorkers);
        Run run;
        run.breakpoints.toggle(script, kChildLine);
        QVERIFY(run.session.start(launch(script)));
        QVERIFY(waitUntil([&] { return run.pausedWithFrames() && run.session.threads().size() == 2; }));
        run.session.stop();
        QVERIFY(waitUntil([&] { return !run.finished.isEmpty(); }));
        QVERIFY(!run.output.contains("sum"));
        QVERIFY(run.session.threads().isEmpty());
        QCOMPARE(run.session.currentProcess(), 0);
    }

    void aFunctionBreakpointStopsOnEntryAndLinesCanBeSkipped() {
        const QString script = write("steps.py", kSteps);
        Run run;
        run.breakpoints.setFunction("count");
        QVERIFY(run.session.start(launch(script)));
        QVERIFY2(waitUntil([&] { return run.pausedWithFrames(); }), qPrintable(run.output + run.session.errorOutput()));
        QCOMPARE(run.session.frames().first().name, QString("count"));

        // 剛進入函式時 Python 不允許跳行，要說明原因 / Python refuses a jump on entry; the reason is reported.
        const auto entry = run.session.frames().first().line;
        bool answered = false, jumped = false;
        QString reason;
        QObject replies;
        const auto answer = [&](bool ok, const QString& message) {
            answered = true;
            jumped = ok;
            reason = message;
        };
        run.session.jumpToLine(script, 7, &replies, answer);
        QVERIFY(waitUntil([&] { return answered; }));
        QVERIFY(!jumped);
        QVERIFY(!reason.trimmed().isEmpty());
        QVERIFY(run.pausedWithFrames());
        QCOMPARE(run.session.frames().first().line, entry);

        run.session.stepOver();
        QVERIFY(waitUntil([&] { return run.pausedWithFrames() && run.session.frames().first().line == 4; }));
        run.session.stepOver();
        QVERIFY(waitUntil([&] { return run.pausedWithFrames() && run.session.frames().first().line == 5; }));
        QVERIFY(run.session.frames().size() > 1);
        answered = false;
        run.session.jumpToLine(script, 6, &replies, answer);
        run.session.selectFrame(1);
        QVERIFY(waitUntil([&] { return answered; }));
        QVERIFY(!jumped && !reason.trimmed().isEmpty());
        QCOMPARE(run.session.currentFrame(), 1);
        QCOMPARE(run.session.frames().first().line, 5);
        run.session.selectFrame(0);
        answered = false;
        run.session.jumpToLine(script, 6, &replies, answer);
        QVERIFY(waitUntil([&] { return answered; }));
        QVERIFY2(jumped, qPrintable(reason));
        QVERIFY(waitUntil([&] { return run.pausedWithFrames() && run.session.frames().first().line == 6; }));
        run.session.resume();
        QVERIFY(waitUntil([&] { return !run.finished.isEmpty(); }));
        QVERIFY2(run.output.contains("total 101"), qPrintable(run.output));
    }

    void justMyCodeDecidesWhetherLibrariesStop_data() {
        QTest::addColumn<bool>("justMyCode");
        QTest::newRow("only my code") << true;
        QTest::newRow("libraries too") << false;
    }

    void justMyCodeDecidesWhetherLibrariesStop() {
        QFETCH(bool, justMyCode);
        const QString script = write("steps.py", kSteps);
        Run run;
        run.breakpoints.setFunction("dumps");
        je::DebugLaunch request = launch(script);
        request.justMyCode = justMyCode;
        QVERIFY(run.session.start(request));
        QVERIFY(waitUntil([&] { return run.pausedWithFrames() || !run.finished.isEmpty(); }));
        QCOMPARE(run.finished.isEmpty(), !justMyCode);
        run.session.stop();
        QVERIFY(waitUntil([&] { return !run.finished.isEmpty(); }));
    }

    void attachingToARunningProgramStopsAndLetsItContinue() {
        const QString script = write("loop.py", "import time\nfor count in range(600):\n    value = count\n    time.sleep(0.1)\n");
        QProcess program;
        program.setProcessChannelMode(QProcess::MergedChannels);
        // 埠號由系統挑，程式把它印出來 / The system picks the port and the program prints it.
        const QString start = QStringLiteral("import debugpy, runpy, sys; print(debugpy.listen(('127.0.0.1', 0))[1], flush=True); "
                                             "runpy.run_path(sys.argv[1], run_name='__main__')");
        program.start(python_, {"-Xfrozen_modules=off", "-c", start, script});
        QByteArray printed;
        QVERIFY(waitUntil([&] { return (printed += program.readAll()).contains('\n'); }));
        const int port = printed.split('\n').first().trimmed().toInt();
        QVERIFY2(port > 0, printed.constData());

        Run run;
        run.breakpoints.toggle(script, 2);
        je::DebugLaunch attach = launch(QString());
        attach.attachPort = port;
        QVERIFY(run.session.start(attach));
        QVERIFY2(waitUntil([&] { return run.pausedWithFrames(); }), qPrintable(run.output + run.session.errorOutput()));
        QCOMPARE(run.session.frames().first().line, 2);
        run.session.stop();
        QVERIFY(waitUntil([&] { return !run.finished.isEmpty(); }));
        QCOMPARE(run.finished.first().first().toBool(), false);
        QCOMPARE(program.state(), QProcess::Running);
        program.kill();
        QVERIFY(program.waitForFinished());
    }

    void attachingToNothingSaysSo() {
        Run run;
        je::DebugLaunch attach = launch(QString());
        attach.attachPort = 1;
        QVERIFY(run.session.start(attach));
        QVERIFY(waitUntil([&] { return !run.finished.isEmpty(); }));
        QCOMPARE(run.finished.first().first().toBool(), true);
        QVERIFY2(run.session.errorOutput().contains("Cannot connect to debugpy at 127.0.0.1:1"), qPrintable(run.session.errorOutput()));
    }

    void functionBreakpointsAreSaved() {
        je::BreakpointStore store;
        store.setFunction("count", {"x > 1", "3", {}, false});
        store.setFunction("work");
        store.toggle("a.py", 1);
        je::BreakpointStore loaded;
        loaded.load(store.save());
        QCOMPARE(loaded.functions(), store.functions());
        QCOMPARE(loaded.lines("a.py"), QList<int>{1});
        QCOMPARE(je::decodeBreakpoints(store.save()).size(), 1);
        loaded.removeFunction("work");
        QCOMPARE(loaded.functions().keys(), QStringList{"count"});
        loaded.clear();
        QVERIFY(loaded.functions().isEmpty());
    }
};

QTEST_MAIN(TestDebugProcesses)

#include "test_debug_processes.moc"
