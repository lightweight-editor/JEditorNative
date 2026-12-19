#include "core/Coverage.h"
#include "core/ProjectLifecycle.h"

#include <QDir>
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
        // 指令裡的路徑用執行平台的分隔符號 / Paths in the command use the host's separators.
        const QString venv = QDir::toNativeSeparators("C:/p/.venv");
        QCOMPARE(je::venvCommand("py.exe", "C:/p/.venv", "uv.exe"),
                 (QStringList{"uv.exe", "venv", venv, "--python", "py.exe"}));
        QCOMPARE(je::venvCommand("py.exe", "C:/p/.venv", ""), (QStringList{"py.exe", "-m", "venv", venv}));
    }

    void environmentToolsRoundTripThroughTheirNames() {
        for (const je::EnvironmentTool tool : je::environmentTools()) {
            QCOMPARE(je::environmentToolFromName(je::environmentToolName(tool)), tool);
        }
        QCOMPARE(je::environmentToolFromName("pipenv"), je::EnvironmentTool::Automatic);
        QCOMPARE(je::environmentToolName(je::EnvironmentTool::Automatic), QString("auto"));
    }

    void eachEnvironmentToolBuildsItsOwnCommand() {
        // 指令裡的路徑用執行平台的分隔符號 / Paths in the command use the host's separators.
        const QString venv = QDir::toNativeSeparators("C:/p/.venv");
        const je::EnvironmentPrograms all{"uv.exe", "virtualenv.exe", "conda.exe"};
        const je::EnvironmentPrograms none;
        je::EnvironmentRequest request{je::EnvironmentTool::Automatic, "py.exe", "C:/p/.venv", "3.12"};
        QCOMPARE(je::environmentCommand(request, all).first(), QString("uv.exe"));
        QCOMPARE(je::environmentCommand(request, none), (QStringList{"py.exe", "-m", "venv", venv}));
        request.tool = je::EnvironmentTool::Venv;
        QCOMPARE(je::environmentCommand(request, all), (QStringList{"py.exe", "-m", "venv", venv}));
        request.tool = je::EnvironmentTool::Uv;
        QCOMPARE(je::environmentCommand(request, all), (QStringList{"uv.exe", "venv", venv, "--python", "py.exe"}));
        QVERIFY(je::environmentCommand(request, none).isEmpty());
        request.tool = je::EnvironmentTool::Virtualenv;
        QCOMPARE(je::environmentCommand(request, all),
                 (QStringList{"virtualenv.exe", venv, "--python", "py.exe"}));
        QCOMPARE(je::environmentCommand(request, none), (QStringList{"py.exe", "-m", "virtualenv", venv}));
        request.tool = je::EnvironmentTool::Conda;
        QCOMPARE(je::environmentCommand(request, all),
                 (QStringList{"conda.exe", "create", "-y", "-p", venv, "python=3.12"}));
        QVERIFY(je::environmentCommand(request, none).isEmpty());
        request.pythonVersion.clear();
        request.baseInterpreter.clear();
        QCOMPARE(je::environmentCommand(request, all).last(), QString("python"));
        request.tool = je::EnvironmentTool::Venv;
        QVERIFY(je::environmentCommand(request, all).isEmpty());
        QVERIFY(je::environmentToolAvailable(je::EnvironmentTool::Virtualenv, none));
        QVERIFY(!je::environmentToolAvailable(je::EnvironmentTool::Conda, none));
        QVERIFY(je::environmentToolAvailable(je::EnvironmentTool::Uv, all));
    }

    void condaGetsTheMinorVersionAndItsRootInterpreter() {
        QCOMPARE(je::pythonVersionForConda("Python 3.12.4\r\n"), QString("3.12"));
        QCOMPARE(je::pythonVersionForConda("not python"), QString());
#ifdef Q_OS_WIN
        QCOMPARE(je::environmentInterpreter("C:/p/.venv", je::EnvironmentTool::Conda), QString("C:/p/.venv/python.exe"));
        QCOMPARE(je::environmentInterpreter("C:/p/.venv", je::EnvironmentTool::Uv), QString("C:/p/.venv/Scripts/python.exe"));
#else
        QCOMPARE(je::environmentInterpreter("/p/.venv", je::EnvironmentTool::Conda), QString("/p/.venv/bin/python"));
#endif
    }

    void environmentProgramsSkipTheProjectAndRelativePaths() {
#ifdef Q_OS_WIN
        QProcessEnvironment environment;
        environment.insert("PATH", "C:/proj/tools;relative;C:/Tools;C:/mc/condabin");
        environment.insert("USERPROFILE", "C:/Users/me");
        QSet<QString> files = {"C:/proj/tools/uv.exe", "relative/uv.exe", "C:/Tools/uv.exe", "C:/Tools/virtualenv.exe",
                               "C:/proj/tools/conda.exe", "C:/mc/Scripts/conda.exe", "C:/Users/me/miniforge3/Scripts/conda.exe"};
        const auto exists = [&files](const QString& path) { return files.contains(path); };
        je::EnvironmentPrograms found = je::findEnvironmentPrograms(environment, "C:/proj", exists);
        QCOMPARE(found.uv, QString("C:/Tools/uv.exe"));
        QCOMPARE(found.virtualenv, QString("C:/Tools/virtualenv.exe"));
        QCOMPARE(found.conda, QString("C:/mc/Scripts/conda.exe"));
        environment.insert("CONDA_EXE", "C:\\Anaconda\\Scripts\\conda.exe");
        files.insert("C:/Anaconda/Scripts/conda.exe");
        QCOMPARE(je::findEnvironmentPrograms(environment, "C:/proj", exists).conda, QString("C:/Anaconda/Scripts/conda.exe"));
        environment.remove("CONDA_EXE");
        files.remove("C:/mc/Scripts/conda.exe");
        QCOMPARE(je::findEnvironmentPrograms(environment, "C:/proj", exists).conda,
                 QString("C:/Users/me/miniforge3/Scripts/conda.exe"));
        environment.insert("CONDA_EXE", "C:/proj/conda.exe");
        files = {"C:/proj/conda.exe"};
        QVERIFY(je::findEnvironmentPrograms(environment, "C:/proj", exists).conda.isEmpty());
#else
        QSKIP("Windows paths");
#endif
    }

    void projectTemplatesWriteTheirSampleFiles() {
        QVERIFY(je::projectTemplateFiles(je::ProjectTemplate::PurePython, false).isEmpty());
        const auto pure = je::projectTemplateFiles(je::ProjectTemplate::PurePython, true);
        QCOMPARE(pure.size(), 1);
        QCOMPARE(pure.first().path, QString("main.py"));
        QCOMPARE(pure.first().text, je::welcomeScript());
        const auto pi = je::projectTemplateFiles(je::ProjectTemplate::RaspberryPiGpio, false);
        QStringList paths;
        for (const auto& file : pi) {
            paths.append(file.path);
            QVERIFY(file.text.endsWith(u'\n'));
        }
        QCOMPARE(paths, QStringList({"main.py", "requirements.txt", "README.md"}));
        QVERIFY(pi.at(0).text.contains("from gpiozero import LED, Button"));
        QVERIFY(pi.at(0).text.contains("if __name__ == \"__main__\":"));
        QCOMPARE(pi.at(1).text, QString("gpiozero\n"));
        QVERIFY(pi.at(2).text.contains("GPIOZERO_PIN_FACTORY=mock"));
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
        // 絕對路徑在 Windows 有磁碟機代號，在 Linux 只從 / 開始
        // Absolute paths carry a drive letter on Windows and start at / elsewhere.
#ifdef Q_OS_WIN
        const QString root = QStringLiteral("C:/p");
#else
        const QString root = QStringLiteral("/p");
#endif
        const QList<je::CoverageRow> rows = je::coverageTree(je::parseCoverageJson(kCoverageJson, root), root);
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
                                                 "--data-file=" + QDir::toNativeSeparators("C:/t/.coverage"), "C:/p/main.py", "--flag"}));
        command.arguments = {"-m", "pytest", "-x"};
        config.interpreterOptions.clear();
        QCOMPARE(je::withCoverage(config, command, "d").arguments.mid(5), (QStringList{"-m", "pytest", "-x"}));
        QCOMPARE(je::coverageJsonArguments("d", "o.json").at(2), QString("json"));
    }
};

QTEST_GUILESS_MAIN(TestProjectLifecycle)
#include "test_project_lifecycle.moc"
