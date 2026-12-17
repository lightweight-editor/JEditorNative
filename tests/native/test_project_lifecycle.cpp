#include "core/Coverage.h"
#include "core/ProjectLifecycle.h"

#include <QFile>
#include <QTemporaryDir>
#include <QSet>
#include <QtTest>

namespace {

const char kCoverageJson[] = R"j({
  "meta": {"version": "7.6.1"},
  "files": {
    "pkg/app.py": {
      "executed_lines": [1, 2, 4, 5],
      "missing_lines": [7],
      "excluded_lines": [],
      "missing_branches": [[4, 7]],
      "executed_branches": [[4, 5]],
      "summary": {"num_statements": 5, "covered_lines": 4, "num_branches": 2, "covered_branches": 1}
    },
    "main.py": {
      "executed_lines": [1],
      "missing_lines": [],
      "missing_branches": [],
      "summary": {"num_statements": 1, "covered_lines": 1, "num_branches": 0, "covered_branches": 0}
    }
  },
  "totals": {"num_statements": 6}
})j";

}  // namespace

class TestProjectLifecycle : public QObject {
    Q_OBJECT

private slots:
    void theApplicationFolderIsNotAProject() {
        QVERIFY(!je::shouldOpenAsProject("", "C:/App"));
        QVERIFY(!je::shouldOpenAsProject("C:/definitely/missing/folder", "C:/App"));
        const QString temp = QDir::tempPath();
        QVERIFY(!je::shouldOpenAsProject(temp, temp));
        QVERIFY(je::shouldOpenAsProject(temp, "C:/Some/Other/App"));
        QVERIFY(je::shouldOpenAsProject(temp, ""));
    }

    void newProjectNamesAvoidExistingFolders() {
        const QSet<QString> taken = {"C:/P/pythonProject", "C:/P/pythonProject1"};
        const auto exists = [&taken](const QString& path) { return taken.contains(path); };
        QCOMPARE(je::suggestProjectName("C:/P", exists), QString("pythonProject2"));
        QCOMPARE(je::defaultProjectsDirectory("C:/Users/me"), QString("C:/Users/me/PycharmProjects"));
        QVERIFY(je::welcomeScript().contains("if __name__ == '__main__':"));
    }

    void venvCreationPrefersUv() {
        QCOMPARE(je::venvCommand("py.exe", "C:/p/.venv", "uv.exe"),
                 (QStringList{"uv.exe", "venv", "C:\\p\\.venv", "--python", "py.exe"}));
        QCOMPARE(je::venvCommand("py.exe", "C:/p/.venv", ""), (QStringList{"py.exe", "-m", "venv", "C:\\p\\.venv"}));
    }

    void fileTemplatesExpandKnownVariables() {
        const je::TemplateContext context{"tool", "Demo", "jeff", QDateTime(QDate(2026, 12, 17), QTime(9, 5))};
        QCOMPARE(je::expandFileTemplate("# ${NAME} in ${PROJECT_NAME}\n# ${USER} ${DATE} ${TIME} ${UNKNOWN}", context),
                 QString("# tool in Demo\n# jeff 2026/12/17 09:05 ${UNKNOWN}"));
        QCOMPARE(je::expandFileTemplate("${YEAR}${", context), QString("2026${"));
    }

    void onlyModifiedLinesLoseTrailingSpacesAndTheCaretLineStays() {
        const QString saved = "a = 1   \nb = 2\n";
        const QString now = "a = 1   \nb = 2\nc = 3  \nd = 4 \t";
        const QSet<size_t> hashes = je::lineHashes(saved);
        QCOMPARE(je::cleanUpForSave(now, je::TrailingSpaces::Modified, hashes, -1, true), QString("a = 1   \nb = 2\nc = 3\nd = 4\n"));
        QCOMPARE(je::cleanUpForSave(now, je::TrailingSpaces::Modified, hashes, 2, false), QString("a = 1   \nb = 2\nc = 3  \nd = 4"));
        QCOMPARE(je::cleanUpForSave(now, je::TrailingSpaces::All, {}, -1, false), QString("a = 1\nb = 2\nc = 3\nd = 4"));
        QCOMPARE(je::cleanUpForSave(now, je::TrailingSpaces::None, {}, -1, false), now);
        QCOMPARE(je::cleanUpForSave("", je::TrailingSpaces::All, {}, -1, true), QString());
        QCOMPARE(je::trailingSpacesFromName("all"), je::TrailingSpaces::All);
        QCOMPARE(je::trailingSpacesName(je::TrailingSpaces::Modified), QString("modified"));
    }

    void coverageJsonIsParsedIntoMarksAndTotals() {
        const je::CoverageReport report = je::parseCoverageJson(kCoverageJson, "C:/p");
        QCOMPARE(report.files.size(), 2);
        QCOMPARE(report.statements, 6);
        QCOMPARE(report.coveredStatements, 5);
        QCOMPARE(report.branches, 2);
        const je::FileCoverage app = report.files.value("C:/p/pkg/app.py");
        QCOMPARE(app.missing, QSet<int>{7});
        QCOMPARE(app.partial, QSet<int>{4});
        const QList<je::CoverageMark> marks = je::coverageMarks(app, 8);
        QCOMPARE(marks.size(), 8);
        QCOMPARE(marks[0], je::CoverageMark::Covered);
        QCOMPARE(marks[2], je::CoverageMark::None);
        QCOMPARE(marks[3], je::CoverageMark::Partial);
        QCOMPARE(marks[6], je::CoverageMark::Missing);
        QCOMPARE(je::coveragePercent(1, 4), 25.0);
        QCOMPARE(je::coveragePercent(0, 0), -1.0);
    }

    void aSingleExtremeLineCannotAllocateAnUnboundedGutter() {
        je::FileCoverage file;
        constexpr int kOutlier = 4 * 1024 * 1024 + 1;
        file.executed.insert(2);
        file.missing.insert(kOutlier);
        const auto marks = je::coverageMarks(file, kOutlier);
        QVERIFY(marks.size() < kOutlier);
        QCOMPARE(marks.at(1), je::CoverageMark::Covered);
    }

    void snapshotsIndexPathsDiscardCancelledWorkAndBoundInput() {
        QTemporaryDir root;
        QFile json(root.filePath("coverage.json"));
        QVERIFY(json.open(QIODevice::WriteOnly));
        json.write(kCoverageJson);
        json.close();
        std::atomic_bool cancel = false;
        const auto read = [&] { return je::readCoverageSnapshot(json.fileName(), root.filePath("src"), root.path(), cancel); };
        auto snapshot = read();
        QCOMPARE(snapshot.state, je::CoverageSnapshot::State::Ready);
        QCOMPARE(snapshot.nodes.size(), 5);
        QCOMPARE(snapshot.nodes.at(0).row.statements, 6);
        QCOMPARE(snapshot.nodes.at(1).row.path, QString("src"));
        QCOMPARE(snapshot.nodes.at(1).children, (QList<int>{2, 4}));
        QCOMPARE(snapshot.nodes.at(3).parent, 2);
        QCOMPARE(snapshot.nodes.at(4).position, 1);
        QCOMPARE(snapshot.marks.size(), 2);
        cancel.store(true);
        QCOMPARE(read().state, je::CoverageSnapshot::State::Empty);
        cancel.store(false);
        QVERIFY(json.open(QIODevice::WriteOnly));
        json.write(R"j({"files":{"a.py":{"executed_lines":[1,2147483647],"missing_branches":[[]]}}})j");
        json.close();
        snapshot = read();
        QVERIFY(snapshot.limited);
        QCOMPARE(snapshot.marks.cbegin()->first(), je::CoverageMark::Covered);
        QVERIFY(json.resize(9 * 1024 * 1024));
        QCOMPARE(read().state, je::CoverageSnapshot::State::TooLarge);
    }

    void theCoverageTreeSumsFolders() {
        const QList<je::CoverageRow> rows = je::coverageTree(je::parseCoverageJson(kCoverageJson, "C:/p"), "C:/p");
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows[0].path, QString("pkg"));
        QVERIFY(rows[0].directory);
        QCOMPARE(rows[0].statements, 5);
        QCOMPARE(rows[1].path, QString("pkg/app.py"));
        QCOMPARE(rows[1].depth, 1);
        QCOMPARE(rows[2].path, QString("main.py"));
    }

    void runCommandsGoUnderCoverage() {
        je::RunConfig config;
        config.interpreterOptions = "-X utf8";
        je::RunCommand command;
        command.program = "py";
        command.arguments = {"-X", "utf8", "C:/p/main.py", "--flag"};
        const je::RunCommand covered = je::withCoverage(config, command, "C:/t/.coverage");
        QCOMPARE(covered.arguments, (QStringList{"-X", "utf8", "-m", "coverage", "run", "--branch",
                                                 "--data-file=C:\\t\\.coverage", "C:/p/main.py", "--flag"}));
        command.arguments = {"-m", "pytest", "-x"};
        config.interpreterOptions.clear();
        QCOMPARE(je::withCoverage(config, command, "d").arguments.mid(5), (QStringList{"-m", "pytest", "-x"}));
        QCOMPARE(je::coverageJsonArguments("d", "o.json").at(2), QString("json"));
    }
};

QTEST_GUILESS_MAIN(TestProjectLifecycle)
#include "test_project_lifecycle.moc"
