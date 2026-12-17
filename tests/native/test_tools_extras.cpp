#include "core/GitGraph.h"
#include "core/PytestResults.h"
#include "core/RunConfig.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

namespace {

void write(const QString& path, const QByteArray& content) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

QByteArray run(const QString& program, const QStringList& arguments, const QString& directory, int* exitCode = nullptr) {
    QProcess process;
    process.setWorkingDirectory(directory);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(program, arguments);
    process.waitForFinished(60000);
    if (exitCode != nullptr) {
        *exitCode = process.exitCode();
    }
    return process.readAll();
}

}  // namespace

class TestToolsExtras : public QObject {
    Q_OBJECT

private slots:
    void theEmbeddedRunnerReportsUnittestAndDoctestResults() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFileInfo::exists(python)) {
            QSKIP("JEDITOR_TEST_PYTHON is not set");
        }
        QTemporaryDir project;
        write(project.filePath("tests/__init__.py"), "");
        write(project.filePath("tests/test_math.py"),
              "import unittest\n\nclass MathTest(unittest.TestCase):\n    def test_ok(self):\n        self.assertEqual(2, 1 + 1)\n\n"
              "    def test_bad(self):\n        self.assertEqual(3, 1 + 1)\n");
        write(project.filePath("calc.py"), "def double(x):\n    \"\"\"\n    >>> double(2)\n    4\n    \"\"\"\n    return x * 2\n");
        je::RunConfig config;
        config.kind = je::RunConfig::Kind::Unittest;
        je::RunCommand command = je::buildRunCommand(config, project.path(), python, QProcessEnvironment::systemEnvironment());
        const QString xml = project.filePath("results.xml");
        int exitCode = 0;
        const QByteArray output = run(command.program, command.arguments + je::junitArguments(xml), project.path(), &exitCode);
        QCOMPARE(exitCode, 1);
        QFile file(xml);
        QVERIFY2(file.open(QIODevice::ReadOnly), output.constData());
        const QList<je::TestCaseResult> results = je::parseJUnitXml(file.readAll());
        QCOMPARE(results.size(), 2);
        const auto bad = std::find_if(results.cbegin(), results.cend(), [](const je::TestCaseResult& r) { return r.name == "test_bad"; });
        QVERIFY(bad != results.cend());
        QCOMPARE(bad->outcome, je::TestCaseResult::Outcome::Failed);
        QCOMPARE(bad->nodeId, QString("tests/test_math.py::MathTest::test_bad"));
        QCOMPARE(bad->line, 6);
        // 依節點 id 重跑失敗的那一個 / Rerun the failing one by its node id.
        file.close();
        const QStringList rerun = je::pytestPrefix(command.arguments) + QStringList{bad->nodeId} + je::junitArguments(xml);
        run(command.program, rerun, project.path());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(je::parseJUnitXml(file.readAll()).size(), 1);
        file.close();
        config.kind = je::RunConfig::Kind::Doctest;
        config.target = "calc.py";
        command = je::buildRunCommand(config, project.path(), python, QProcessEnvironment::systemEnvironment());
        run(command.program, command.arguments + je::junitArguments(xml), project.path(), &exitCode);
        QCOMPARE(exitCode, 0);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QList<je::TestCaseResult> doctests = je::parseJUnitXml(file.readAll());
        QCOMPARE(doctests.size(), 1);
        QCOMPARE(doctests.first().outcome, je::TestCaseResult::Outcome::Passed);
    }

    void aRealMergeHistoryIsLaidOutInTwoLanes() {
        const QString git = QStandardPaths::findExecutable("git");
        if (git.isEmpty()) {
            QSKIP("git is not on PATH");
        }
        QTemporaryDir repository;
        const QString root = repository.path();
        const QStringList identity = {"-c", "user.name=Test", "-c", "user.email=test@example.com"};
        run(git, {"init", "-q", "-b", "main"}, root);
        write(root + "/a.txt", "1\n");
        run(git, {"add", "."}, root);
        run(git, identity + QStringList{"commit", "-q", "-m", "base"}, root);
        run(git, {"checkout", "-q", "-b", "feature"}, root);
        write(root + "/b.txt", "2\n");
        run(git, {"add", "."}, root);
        run(git, identity + QStringList{"commit", "-q", "-m", "feature work"}, root);
        run(git, {"checkout", "-q", "main"}, root);
        write(root + "/c.txt", "3\n");
        run(git, {"add", "."}, root);
        run(git, identity + QStringList{"commit", "-q", "-m", "main work"}, root);
        run(git, identity + QStringList{"merge", "-q", "--no-ff", "-m", "merge feature", "feature"}, root);
        const QList<je::GitLogCommit> commits =
            je::parseGitLogRecords(run(git, {"log", "--date-order", je::gitLogFormat(), "--all"}, root));
        QCOMPARE(commits.size(), 4);
        QCOMPARE(commits.first().subject, QString("merge feature"));
        QCOMPARE(commits.first().parents.size(), 2);
        QVERIFY(commits.first().refs.contains("main"));
        QStringList lanes;
        const QList<je::GraphRow> rows = je::layoutGraph(commits, lanes);
        QCOMPARE(rows.first().lower.size(), 2);
        QCOMPARE(rows.last().lane, 0);
        QCOMPARE(rows.last().upper.size(), 2);
        QVERIFY(lanes.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestToolsExtras)
#include "test_tools_extras.moc"
