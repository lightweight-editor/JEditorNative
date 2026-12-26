#include "core/Coverage.h"
#include "core/ProjectLifecycle.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 120000;

}  // namespace

/// 對真正的 coverage.py 與 venv 建立的整合測試；沒有測試用的 Python 或 coverage 時跳過。
/// Integration tests against real coverage.py and venv creation; skipped without a test Python or coverage.
class TestCoverageIntegration : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        python_ = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python_.isEmpty() || !QFile::exists(python_)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
    }

    void aRunUnderCoverageProducesLineAndBranchData() {
        QProcess probe;
        probe.start(python_, {"-c", "import coverage"});
        QVERIFY(probe.waitForFinished(kTimeoutMs));
        if (probe.exitCode() != 0) {
            QSKIP("coverage is not installed for the test interpreter");
        }
        QTemporaryDir dir;
        QFile script(dir.filePath("app.py"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("def f(x):\n    if x:\n        return 1\n    return 2\n\nprint(f(1))\n");
        script.close();
        je::RunConfig config;
        je::RunCommand command{python_, {dir.filePath("app.py")}, dir.path(), QProcessEnvironment::systemEnvironment()};
        const QString data = dir.filePath(".coverage");
        command = je::withCoverage(config, command, data);
        QProcess run;
        run.setWorkingDirectory(dir.path());
        run.start(command.program, command.arguments);
        QVERIFY(run.waitForFinished(kTimeoutMs));
        QCOMPARE(run.exitCode(), 0);
        QProcess report;
        report.setWorkingDirectory(dir.path());
        report.start(python_, je::coverageJsonArguments(data, dir.filePath("coverage.json")));
        QVERIFY(report.waitForFinished(kTimeoutMs));
        QCOMPARE(report.exitCode(), 0);
        QFile json(dir.filePath("coverage.json"));
        QVERIFY(json.open(QIODevice::ReadOnly));
        const je::CoverageReport parsed = je::parseCoverageJson(json.readAll(), dir.path());
        const je::FileCoverage file = parsed.files.value(QDir::cleanPath(dir.filePath("app.py")));
        QVERIFY2(file.statements > 0, qPrintable(parsed.files.keys().join(", ")));
        QVERIFY(file.missing.contains(4));
        QVERIFY(file.partial.contains(2));
        QVERIFY(file.executed.contains(3));
    }

    void caseMarksRequireMatchingLocalProvenance() {
        je::CoverageSnapshot snapshot;
        snapshot.state = je::CoverageSnapshot::State::Ready;
        snapshot.marks["app"] = {je::CoverageMark::Partial, je::CoverageMark::Missing};
        const QString id = "test_calc.py::test_cap[2]";
        QVERIFY(!snapshot.forCase(id, "tree", "config"));
        snapshot.source = {1, id, "tree", "config"};
        QVERIFY(snapshot.forCase(id, "tree", "config"));
        QVERIFY(!snapshot.forCase(id, "new", "config"));
        QVERIFY(!snapshot.forCase(id, "tree", "other"));
        QVERIFY(!snapshot.forCase("test_calc.py::test_cap[1]", "tree", "config"));
    }

    void aVirtualEnvironmentIsCreatedWithTheVenvModule() {
        QTemporaryDir dir;
        const QStringList command = je::venvCommand(python_, dir.filePath("env"), QString());
        QProcess process;
        process.start(command.first(), command.mid(1));
        QVERIFY(process.waitForFinished(kTimeoutMs));
        QCOMPARE(process.exitCode(), 0);
        QVERIFY(QFile::exists(dir.filePath("env/Scripts/python.exe")) || QFile::exists(dir.filePath("env/bin/python")));
    }

private:
    QString python_;
};

QTEST_GUILESS_MAIN(TestCoverageIntegration)
#include "test_coverage_integration.moc"
