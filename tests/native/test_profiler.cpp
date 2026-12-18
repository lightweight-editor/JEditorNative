#include "core/Profiler.h"
#include "core/ProfileQuery.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 30000;

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

// 第三方分析器只在測試直譯器已安裝時才測 / Third-party profilers run only when the test interpreter has them.
bool hasModule(const QString& python, const QString& module) {
    QProcess probe;
    probe.start(python, {"-c", "import " + module});
    return probe.waitForFinished(kTimeoutMs) && probe.exitStatus() == QProcess::NormalExit && probe.exitCode() == 0;
}

int findFunction(const je::ProfileReport& report, const QString& name) {
    for (int i = 0; i < report.functions.size(); ++i) {
        if (report.functions[i].name == name) {
            return i;
        }
    }
    return -1;
}

}  // namespace

class TestProfiler : public QObject {
    Q_OBJECT

private slots:
    void rejectInvalidOrOversizedReports() {
        using State = je::ProfileReport::State;
        QTemporaryDir dir;
        const auto path = dir.filePath("profile.json");
        std::atomic_bool cancel = false;
        const auto read = [&] { return je::readProfileReport(path, dir.path(), dir.path(), cancel).state; };
        QCOMPARE(read(), State::Missing);
        QVERIFY(writeFile(path, QByteArray("invalid JSON")));
        QCOMPARE(read(), State::Invalid);
        const auto valid = QByteArray(R"({"version":2,"profiler":"cprofile","counted":true,"elapsed":0.1,"calls":2,)"
                                      R"("truncated":false,"functions":[["x","x.py",3,2,0,0.1,0.1]],"edges":[[0,0,1,0.1,0.1]]})");
        QVERIFY(writeFile(path, valid));
        QCOMPARE(read(), State::Ready);
        const auto malformed = [&](QByteArray from, QByteArray to) {
            QVERIFY(writeFile(path, QByteArray(valid).replace(from, to)));
            QCOMPARE(read(), State::Invalid);
        };
        malformed("version\":2", "version\":1");
        malformed("cprofile", "unknown");
        malformed("counted\":true", "counted\":false");
        malformed("0,0,1", "0,2,1");
        malformed("0,0,1", "0,0,-1");
        malformed("3,2,0", "3,2,4");
        malformed("0.1", "-1");
        malformed("0.1", "1e300");
        malformed("x.py", QByteArray(4096, 'x'));
        QVERIFY(writeFile(path, QByteArray(je::kMaxProfileBytes + 1, ' ')));
        QCOMPARE(read(), State::TooLarge);
        cancel = true;
        QCOMPARE(read(), State::Cancelled);
    }

    void readSampledReportsWithoutCallCounts() {
        using State = je::ProfileReport::State;
        QTemporaryDir dir;
        const auto path = dir.filePath("profile.json");
        const auto read = [&] { return je::readProfileReport(path, dir.path(), dir.path(), std::atomic_bool{false}); };
        const auto sampled = QByteArray(R"({"version":2,"profiler":"pyinstrument","counted":false,"elapsed":0.1,"calls":40,)"
                                        R"("truncated":false,"functions":[["a","a.py",1,0,0,0.0,0.1],["b","b.py",2,0,0,0.1,0.1]],)"
                                        R"("edges":[[0,1,0,0.1,0.1]]})");
        QVERIFY(writeFile(path, sampled));
        auto report = read();
        QCOMPARE(report.state, State::Ready);
        QCOMPARE(report.profiler, je::ProfilerKind::Pyinstrument);
        QVERIFY(!report.counted);
        QCOMPARE(report.calls, 40);
        QCOMPARE(report.functions[1].incoming.size(), 1);
        // 取樣報告的次數必須是 0；yappi 報告必須有次數。
        // Sampled rows must have zero counts, and a yappi report must count calls.
        QVERIFY(writeFile(path, QByteArray(sampled).replace("1,0,0,0.0", "1,3,0,0.0")));
        QCOMPARE(read().state, State::Invalid);
        QVERIFY(writeFile(path, QByteArray(sampled).replace("pyinstrument\",\"counted\":false", "yappi-cpu\",\"counted\":true")));
        QCOMPARE(read().state, State::Invalid);
        const auto empty = QByteArray(R"({"version":2,"profiler":"pyinstrument","counted":false,"elapsed":0.001,"calls":0,)"
                                      R"("truncated":false,"functions":[],"edges":[]})");
        QVERIFY(writeFile(path, empty));
        report = read();
        QCOMPARE(report.state, State::Ready);
        QVERIFY(report.functions.isEmpty());
    }

    void profilerIdentifiersRoundTrip() {
        for (const auto kind : je::kProfilerKinds) {
            QCOMPARE(je::profilerFromId(je::profilerId(kind)), kind);
            QVERIFY(!je::profilerLabel(kind).isEmpty());
            QCOMPARE(je::profilerPackage(kind).isEmpty(), kind == je::ProfilerKind::CProfile);
        }
        QCOMPARE(je::profilerFromId("unknown"), je::ProfilerKind::CProfile);
        QCOMPARE(je::profilerFromId({}), je::ProfilerKind::CProfile);
        QVERIFY(!je::profilerCountsCalls(je::ProfilerKind::Pyinstrument));
        QVERIFY(je::profilerCountsCalls(je::ProfilerKind::YappiWall));
        QTemporaryDir dir;
        je::RunConfig config;
        const auto target = dir.filePath("target.py");
        const auto launch = je::prepareProfile(config, {"python", {target}}, dir.path(), je::ProfilerKind::YappiCpu);
        QVERIFY2(launch.error.isEmpty(), qPrintable(launch.error));
        QCOMPARE(launch.command.arguments.size(), 4);
        QCOMPARE(launch.command.arguments[1], launch.reportPath);
        QCOMPARE(launch.command.arguments[2], "yappi-cpu");
        QCOMPARE(launch.command.arguments[3], target);
    }

    void cannotStartShellOrChangeTarget() {
        QTemporaryDir dir;
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Shell;
        je::RunCommand command{"pwsh", {"-File", dir.filePath("start.ps1")}};
        QVERIFY(!je::prepareProfile(config, command, dir.path()).error.isEmpty());
        config.kind = je::RunConfig::Kind::Module;
        command = {"python", {"-m"}};
        QVERIFY(!je::prepareProfile(config, command, dir.path()).error.isEmpty());
        command = {"python", {"-m", "target"}};
        config.interpreterOptions = "-X utf8";
        QVERIFY(!je::prepareProfile(config, command, dir.path()).error.isEmpty());
        config.interpreterOptions.clear();
        command.nativeArguments = "native";
        QVERIFY(!je::prepareProfile(config, command, dir.path()).error.isEmpty());
    }

    void querySortsNumericallyAndUsesPerEdgeCounts() {
        je::ProfileReport report;
        report.functions = {{"caller", "/src/app.py", 2, true, 0, {100, 0.1, 1.2}, {}, {0, 1}},
                            {"leaf", "/src/calc.py", 3, true, 0, {8, 0.5, 0.5}, {0}, {}},
                            {"leaf", "/vendor/algo.py", 4, false, 0, {9, 0.7, 0.7}, {1}, {}}};
        report.edges = {{0, 1, {4, 0.25, 0.25}}, {0, 2, {9, 0.7, 0.7}}};
        je::ProfileQuery query;
        const auto rows = [&] { return je::queryProfile(report, query, std::atomic_bool{false}); };
        query.column = je::ProfileColumn::Calls;
        auto found = rows();
        QCOMPARE(found.rows.size(), 3);
        QCOMPARE(found.rows.first().function, 0);
        QCOMPARE(found.hotspots.first(), 2);
        query.filter = "LEAF";
        query.projectOnly = true;
        found = rows();
        QCOMPARE(found.rows.size(), 1);
        QCOMPARE(found.rows[0].source, "calc.py:3");
        query.projectOnly = false;
        query.filter = "vendor";
        QCOMPARE(rows().rows[0].function, 2);
        query = {};
        query.focus = 0;
        query.scope = je::ProfileQuery::Scope::Callees;
        query.order = Qt::AscendingOrder;
        found = rows();
        QCOMPARE(found.rows.size(), 2);
        QCOMPARE(found.rows.first().function, 1);
        QCOMPARE(found.rows.first().timing.calls, 4);
        query.scope = je::ProfileQuery::Scope::Callers;
        query.focus = 1;
        found = rows();
        QCOMPARE(found.rows.size(), 1);
        QCOMPARE(found.rows.first().function, 0);
        QCOMPARE(found.rows.first().timing.selfSeconds, 0.25);
        QVERIFY(je::queryProfile(report, query, std::atomic_bool{true}).rows.isEmpty());
        query.focus = 99;
        QVERIFY(rows().rows.isEmpty());
    }

    void profileRealPython_data() {
        QTest::addColumn<bool>("module");
        QTest::newRow("script") << false;
        QTest::newRow("module") << true;
    }

    void profileRealPython() {
        QFETCH(bool, module);
        QTemporaryDir project, results;
        const QString file = project.filePath(module ? "target.py" : "中文 script.py");
        const QByteArray script = "import os, sys, helper\n"
                                  "assert __name__ == '__main__'\n"
                                  "assert sys.argv[1:] == ['two words', '--literal']\n"
                                  "assert os.environ['PROFILE_RUN'] == 'yes'\n"
                                  "def leaf(n): return n * 2\n"
                                  "def caller(n): return leaf(n)\n"
                                  "def recurse(n): return recurse(n - 1) if n else 1\n"
                                  "for _ in range(4): print(caller(helper.n))\n"
                                  "assert recurse(3) == 1\n"
                                  "raise SystemExit(0)\n";
        QVERIFY(writeFile(file, script));
        QVERIFY(writeFile(project.filePath("helper.py"), "n=3\n"));
        QVERIFY(writeFile(project.filePath("profile.py"), "raise RuntimeError('profile.py shadowed cProfile')\n"));
        je::RunConfig config;
        config.kind = module ? je::RunConfig::Kind::Module : je::RunConfig::Kind::Script;
        config.target = module ? "target" : file;
        config.parameters = "\"two words\" --literal";
        config.interpreterOptions = "-X utf8";
        config.environment = "PROFILE_RUN=yes";
        je::ProfileReport report;
        execute(config, project.path(), results.path(), report);
        if (report.state != je::ProfileReport::State::Ready) {
            return;
        }
        QVERIFY(!report.truncated);
        QVERIFY(report.elapsedSeconds > 0);
        const int caller = findFunction(report, "caller");
        const int leaf = findFunction(report, "leaf");
        const int recurse = findFunction(report, "recurse");
        QVERIFY(caller >= 0 && leaf >= 0 && recurse >= 0);
        const auto& function = report.functions[leaf];
        QCOMPARE(function.path, file);
        QCOMPARE(function.line, 5);
        QVERIFY(function.inProject);
        QCOMPARE(function.timing.calls, 4);
        QCOMPARE(report.functions[recurse].recursiveCalls, 3);
        QCOMPARE(function.incoming.size(), 1);
        const int edge = function.incoming.first();
        QVERIFY(report.functions[caller].outgoing.contains(edge));
        QCOMPARE(report.edges[edge].caller, caller);
        QCOMPARE(report.edges[edge].callee, leaf);
        QCOMPARE(report.edges[edge].timing.calls, 4);
    }

    void profileWithThirdPartyProfilers_data() {
        QTest::addColumn<int>("kind");
        QTest::newRow("yappi wall") << static_cast<int>(je::ProfilerKind::YappiWall);
        QTest::newRow("yappi cpu") << static_cast<int>(je::ProfilerKind::YappiCpu);
        QTest::newRow("pyinstrument") << static_cast<int>(je::ProfilerKind::Pyinstrument);
    }

    void profileWithThirdPartyProfilers() {
        QFETCH(int, kind);
        const auto profiler = static_cast<je::ProfilerKind>(kind);
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !hasModule(python, je::profilerPackage(profiler))) {
            QSKIP("the test interpreter lacks this profiler");
        }
        QTemporaryDir project, results;
        je::RunConfig config;
        config.target = project.filePath("threads.py");
        const QByteArray script = "import threading, time\n"
                                  "def leaf(n): return n * 2\n"
                                  "def caller(n): return leaf(n)\n"
                                  "def recurse(n): return recurse(n - 1) if n else 1\n"
                                  "def spin():\n"
                                  "    end = time.perf_counter() + 0.2\n"
                                  "    while time.perf_counter() < end: caller(1)\n"
                                  "worker = threading.Thread(target=lambda: [caller(2) for _ in range(3)])\n"
                                  "worker.start(); worker.join()\n"
                                  "assert recurse(3) == 1\n"
                                  "spin()\n";
        QVERIFY(writeFile(config.target, script));
        je::ProfileReport report;
        execute(config, project.path(), results.path(), report, profiler);
        if (report.state != je::ProfileReport::State::Ready) {
            return;
        }
        QCOMPARE(report.profiler, profiler);
        QCOMPARE(report.counted, je::profilerCountsCalls(profiler));
        const int spin = findFunction(report, "spin");
        QVERIFY(spin >= 0);
        QCOMPARE(report.functions[spin].path, config.target);
        QVERIFY(report.functions[spin].timing.totalSeconds > 0);
        if (!report.counted) {
            QVERIFY(report.calls > 0);
            QCOMPARE(report.functions[spin].timing.calls, 0);
            return;
        }
        // yappi 合併所有執行緒：工作執行緒的 3 次呼叫也算在內。
        // yappi merges every thread, so the worker thread's three calls count too.
        const int recurse = findFunction(report, "recurse");
        QVERIFY(recurse >= 0);
        QCOMPARE(report.functions[recurse].timing.calls, 4);
        QCOMPARE(report.functions[recurse].recursiveCalls, 3);
        const int caller = findFunction(report, "caller");
        QVERIFY(caller >= 0 && report.functions[caller].timing.calls > 3);
        const int leaf = findFunction(report, "leaf");
        QVERIFY(leaf >= 0 && !report.functions[leaf].incoming.isEmpty());
    }

    void capHugeProfilesInPython() {
        QTemporaryDir project, results;
        je::RunConfig config;
        config.target = project.filePath("large.py");
        QVERIFY(writeFile(config.target, "for n in range(5000):\n    exec(f'def task_{n}(): pass\\ntask_{n}()')\n"));
        je::ProfileReport report;
        execute(config, project.path(), results.path(), report);
        if (report.state != je::ProfileReport::State::Ready) {
            return;
        }
        QVERIFY(report.truncated);
        QVERIFY(report.functions.size() <= je::kMaxProfileFunctions);
        QVERIFY(report.edges.size() <= je::kMaxProfileEdges);
        QVERIFY(report.calls > 5000);
    }

private:
    void execute(const je::RunConfig& config, const QString& project, const QString& dir, je::ProfileReport& report,
                 je::ProfilerKind profiler = je::ProfilerKind::CProfile) {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        const auto command = je::buildRunCommand(config, project, python, QProcessEnvironment::systemEnvironment());
        const auto launch = je::prepareProfile(config, command, dir, profiler);
        QVERIFY2(launch.error.isEmpty(), qPrintable(launch.error));
        QCOMPARE(launch.command.environment, command.environment);
        QCOMPARE(launch.command.workingDirectory, project);
        QCOMPARE(launch.command.program, python);
        QProcess process;
        process.setWorkingDirectory(launch.command.workingDirectory);
        process.setProcessEnvironment(launch.command.environment);
        process.start(launch.command.program, launch.command.arguments);
        QVERIFY(process.waitForFinished(kTimeoutMs));
        QVERIFY2(process.exitCode() == 0, process.readAllStandardError().constData());
        QVERIFY(QFileInfo(launch.reportPath).size() <= je::kMaxProfileBytes);
        report = je::readProfileReport(launch.reportPath, project, project, std::atomic_bool{false});
        QCOMPARE(report.state, je::ProfileReport::State::Ready);
    }
};

QTEST_GUILESS_MAIN(TestProfiler)
#include "test_profiler.moc"
