#include "core/CodeInspection.h"
#include "core/InspectionRules.h"
#include "ui/CodeEditor.h"
#include "ui/LspManager.h"
#include "ui/NotebookWindow.h"
#include "ui/ProblemsPanel.h"
#include "ui/RefactorIntegration.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QToolButton>
#include <QTreeWidget>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 30000;

void writeFile(const QString& path, const QByteArray& content) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(content), content.size());
}

je::InspectionRequest requestFor(const QString& root) {
    je::InspectionRequest request;
    request.root = root;
    request.python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
    return request;
}

QPushButton* applyButton(QDialog* dialog) {
    auto* box = dialog->findChild<QDialogButtonBox*>();
    for (auto* button : box->buttons()) {
        if (box->buttonRole(button) == QDialogButtonBox::AcceptRole) {
            return qobject_cast<QPushButton*>(button);
        }
    }
    return nullptr;
}

QAction* findAction(const QMenu& menu, const QKeySequence& keys) {
    for (auto* action : menu.actions()) {
        if (action->shortcut() == keys) {
            return action;
        }
    }
    return nullptr;
}

}  // namespace

class TestInspections final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
        QVERIFY(QFileInfo::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON")));
        qRegisterMetaType<je::ProblemsByFile>();
    }

    void inspectionCommandsAreInTheCodeMenu() {
        QWidget owner;
        je::RefactorIntegration integration(&owner, {});
        QMenu menu;
        integration.addCodeActions(&menu);
        QVERIFY(findAction(menu, QKeySequence("Alt+Shift+I")));
        QVERIFY(findAction(menu, QKeySequence("Ctrl+Alt+Shift+I")));
        QVERIFY(findAction(menu, QKeySequence("Ctrl+Alt+Shift+H")));
    }

    void buildProjectWaitsForSaveAndReportsIncrementalResults() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir("ignored"));
        const auto good = dir.filePath("one.py");
        const auto bad = dir.filePath("two.py");
        writeFile(good, "open('executed.txt', 'w')\n");
        writeFile(bad, "answer = 1\n");
        writeFile(dir.filePath("ignored/broken.py"), "!\n");
        QWidget owner;
        std::function<void()> resume;
        je::ProblemsByFile problems;
        QStringList notes;
        int reports = 0;
        je::RefactorIntegration::Hooks hooks;
        hooks.projectRoot = [&] { return dir.path(); };
        hooks.interpreter = [] { return qEnvironmentVariable("JEDITOR_TEST_PYTHON"); };
        hooks.excludedFolders = [] { return QStringList{"ignored"}; };
        hooks.saveAll = [&](std::function<void()> callback) {
            resume = std::move(callback);
            return false;
        };
        hooks.showInspection = [&](const je::ProblemsByFile& report, const QStringList& info) {
            ++reports;
            problems = report;
            notes = info;
        };
        je::RefactorIntegration integration(&owner, hooks);
        QMenu menu;
        integration.addCodeActions(&menu);
        auto* build = findAction(menu, QKeySequence("Ctrl+F9"));
        QVERIFY(build);
        build->trigger();
        QVERIFY(resume);
        QCOMPARE(reports, 0);
        writeFile(bad, "a = 1\nreturn a\n");
        resume();
        QTRY_COMPARE_WITH_TIMEOUT(reports, 1, kTimeoutMs);
        QCOMPARE(problems.keys(), QStringList{bad});
        const auto diagnostic = problems.value(bad).first();
        QCOMPARE(diagnostic.code, QString("PYCOMPILE"));
        QCOMPARE(diagnostic.range.start.line, 1);
        QCOMPARE(diagnostic.severity, je::DiagnosticSeverity::Error);
        QVERIFY(!QFileInfo::exists(dir.filePath("executed.txt")));
        QVERIFY(!QFileInfo::exists(dir.filePath("__pycache__")));
        writeFile(bad, "a = 2\n");
        build->trigger();
        resume();
        QTRY_COMPARE_WITH_TIMEOUT(reports, 2, kTimeoutMs);
        QVERIFY(problems.isEmpty());
        QVERIFY2(notes.value(0).contains("1 unchanged"), qPrintable(notes.join(" | ")));
    }

    void namedChecksUseOneKnownTool() {
        QSet<QString> codes;
        for (const auto& rule : je::namedInspections()) {
            QVERIFY(!codes.contains(rule.code));
            codes.insert(rule.code);
            QCOMPARE(je::findInspectionRule(rule.code), &rule);
        }
        QCOMPARE(je::findInspectionRule("F401")->tool, je::InspectionTool::Ruff);
        QCOMPARE(je::findInspectionRule("reportUndefinedVariable")->tool, je::InspectionTool::Pyright);
        QTemporaryDir project;
        auto request = requestFor(project.path());
        je::InspectionRunner runner;
        request.rule = "unknown";
        QVERIFY(!runner.start(request));
        request.rule = "F821";
        QVERIFY(!runner.start(request));
        QVERIFY(!runner.isRunning());
    }

    void namedChecksDiscoverToolsWithoutBlockingStartup() {
        QTemporaryDir project;
        auto request = requestFor(project.path());
        const auto scripts = QFileInfo(request.python).absolutePath();
        if (QStandardPaths::findExecutable("ruff", {scripts}).isEmpty()) {
            QSKIP("Install Ruff beside the test interpreter.");
        }
        const auto originalPath = qgetenv("PATH");
        const auto restore = qScopeGuard([originalPath] { qputenv("PATH", originalPath); });
        qputenv("PATH", scripts.toLocal8Bit() + QDir::listSeparator().toLatin1() + originalPath);
        request.rule = "F401";
        request.document = je::InspectionDocument{project.filePath("draft.py"), "import unused\n"};
        request.discoverTools = true;
        je::InspectionRunner runner;
        QSignalSpy finished(&runner, &je::InspectionRunner::finished);
        QVERIFY(runner.start(request));
        QVERIFY(runner.isRunning());
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, kTimeoutMs);
        const auto result = qvariant_cast<je::ProblemsByFile>(finished.first().first());
        QCOMPARE(result.value(request.document->path).size(), 1);
        QCOMPARE(result.value(request.document->path).first().code, QString("F401"));
    }

    void profilesAreScopedAndLegacyChecksAreOptIn() {
        QTemporaryDir a;
        QTemporaryDir b;
        const auto file = a.filePath("mod.py");
        const auto defaults = je::defaultInspections(je::InspectionTarget::Python);
        QVERIFY(defaults.contains("JE005"));
        QVERIFY(!defaults.contains("JE013"));
        QVERIFY(!defaults.contains("JE019"));
        QVERIFY(!defaults.contains("JE012"));
        QCOMPARE(je::fileInspections(a.path(), file), defaults);
        je::saveFileInspections(a.path(), file, {});
        QVERIFY(je::fileInspections(a.path(), file).isEmpty());
        QCOMPARE(je::fileInspections(b.path(), file), defaults);
        je::saveFileInspections(a.path(), file, {"JE019"});
        QCOMPARE(je::fileInspections(a.path(), a.filePath("./mod.py")), QStringList{"JE019"});
        je::saveFileInspections(a.path(), file, defaults);
        QVERIFY(je::inspectionProfiles(a.path()).isEmpty());
        QCOMPARE(je::inspectionTarget("requirements/local.txt"), je::InspectionTarget::Dependencies);
        QCOMPARE(je::inspectionTarget("NOTES.IPYNB"), je::InspectionTarget::Notebook);
        QCOMPARE(je::inspectionTarget("notes.txt"), je::InspectionTarget::Unsupported);
    }

    void projectChecksRespectExclusionsAndFileOverrides() {
        QTemporaryDir project;
        const auto a = project.filePath("a.py");
        const auto b = project.filePath("b.py");
        const auto c = project.filePath("c.py");
        const auto deps = project.filePath("requirements/local.txt");
        QVERIFY(QDir(project.path()).mkpath("requirements"));
        writeFile(deps, "jeditor-imaginary-dependency-for-tests==1.0\n");
        QVERIFY(QDir(project.path()).mkpath("excluded"));
        writeFile(a, "x = 1 / 0");
        writeFile(b, "y = 2 / 0");
        writeFile(c, "class Classic: pass");
        writeFile(project.filePath("excluded/hidden.py"), "u = 4 / 0");
        je::saveFileInspections(project.path(), b, {});
        je::saveFileInspections(project.path(), c, {"JE013"});
        je::InspectionRunner runner;
        QSignalSpy done(&runner, &je::InspectionRunner::finished);
        auto request = requestFor(project.path());
        request.excluded = {"excluded"};
        QVERIFY(runner.start(request));
        QVERIFY(runner.isRunning());
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QVERIFY(!runner.isRunning());
        const auto output = done.takeFirst();
        QVERIFY2(output[1].toStringList().isEmpty(), qPrintable(output[1].toStringList().join(" ")));
        const auto report = output[0].value<je::ProblemsByFile>();
        QCOMPARE(report.size(), 3);
        QCOMPARE(report.value(deps).size(), 1);
        QCOMPARE(report.value(deps).first().code, QString("JE001"));
        QCOMPARE(report.value(a).size(), 1);
        QCOMPARE(report.value(a).first().code, QString("JE005"));
        QCOMPARE(report.value(c).size(), 1);
        QCOMPARE(report.value(c).first().code, QString("JE013"));
        request.rule = "JE005";
        QVERIFY(runner.start(request));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        const auto named = done.takeFirst()[0].value<je::ProblemsByFile>();
        QCOMPARE(named.size(), 2);
        QVERIFY(named.contains(b) && named.contains(a));
    }

    void builtinAndExternalReportsShareTheSamePathAndCoordinates() {
        QTemporaryDir project;
        auto request = requestFor(project.path());
        const auto scripts = QFileInfo(request.python).absoluteDir();
#ifdef Q_OS_WIN
        request.ruff = scripts.filePath("ruff.exe");
        request.pyright = scripts.filePath("basedpyright.exe");
#else
        request.ruff = scripts.filePath("ruff");
        request.pyright = scripts.filePath("basedpyright");
#endif
        if (!QFileInfo::exists(request.ruff) || !QFileInfo::exists(request.pyright)) {
            QSKIP("Install Ruff and basedpyright beside the test interpreter to run the combined test.");
        }
        const auto path = project.filePath("sample.py");
        writeFile(project.filePath("ruff.toml"), "fix = true\n");
        writeFile(path, QString::fromUtf8("import sys\n'🐍'; v=mystery_name\n4/0\n").toUtf8());
        je::InspectionRunner runner;
        QSignalSpy done(&runner, &je::InspectionRunner::finished);
        QVERIFY(runner.start(request));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 90000);
        const auto output = done.takeFirst();
        QVERIFY2(output[1].toStringList().isEmpty(), qPrintable(output[1].toStringList().join(" ")));
        const auto report = output[0].value<je::ProblemsByFile>();
        QCOMPARE(report.size(), 1);
        QSet<QString> sources;
        bool foundUnicode = false;
        for (const auto& diagnostic : report.value(path)) {
            sources.insert(diagnostic.source);
            if (diagnostic.code == "F821") {
                QCOMPARE(diagnostic.range.start, (je::LspPosition{1, 8}));
                foundUnicode = true;
            }
        }
        QVERIFY(foundUnicode);
        QCOMPARE(sources, (QSet<QString>{"JEditor", "Ruff", "basedpyright"}));

        QFile original(path);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QVERIFY(original.readAll().startsWith("import sys"));
        request.rule = "F821";
        request.document = je::InspectionDocument{path, QString::fromUtf8("'🐍'; x = unknown\n")};
        QVERIFY(runner.start(request));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        const auto current = done.takeFirst()[0].value<je::ProblemsByFile>();
        QCOMPARE(current.value(path).size(), 1);
        QCOMPARE(current.value(path).first().code, QString("F821"));
        QCOMPARE(current.value(path).first().range.start, (je::LspPosition{0, 10}));

        request.rule = "reportUndefinedVariable";
        request.document.reset();
        QVERIFY(runner.start(request));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 90000);
        const auto result = done.takeFirst();
        QVERIFY2(result[1].toStringList().isEmpty(), qPrintable(result[1].toStringList().join(" ")));
        const auto pyright = result[0].value<je::ProblemsByFile>();
        QCOMPARE(pyright.size(), 1);
        QCOMPARE(je::pathKey(pyright.cbegin().key()), je::pathKey(path));
        QCOMPARE(pyright.cbegin()->size(), 1);
        QCOMPARE(pyright.cbegin()->first().code, QString("reportUndefinedVariable"));
    }

    void problemBatchesAndStopButtonCanBeSuperseded() {
        je::LspManager manager;
        je::ProblemsPanel panel(&manager);
        auto* tree = panel.findChild<QTreeWidget*>();
        auto* button = panel.findChild<QToolButton*>();
        QVERIFY(tree && button);
        QSignalSpy cancelled(&panel, &je::ProblemsPanel::stopInspectionRequested);
        QSignalSpy inspect(&panel, &je::ProblemsPanel::inspectRequested);
        panel.setInspectionRunning(true);
        button->click();
        QCOMPARE(cancelled.size(), 1);
        QCOMPARE(inspect.size(), 0);
        panel.setInspectionRunning(false);
        button->click();
        QCOMPARE(inspect.size(), 1);
        je::ProblemsByFile old;
        for (int i = 0; i < 2000; ++i) {
            old["a.py"].append(je::Diagnostic{});
        }
        panel.setInspectionResults(old);
        je::Diagnostic current;
        current.range.start = {6, 4};
        panel.setInspectionResults({{"b.py", {current}}});
        QTRY_COMPARE(tree->topLevelItemCount(), 1);
        QCOMPARE(tree->topLevelItem(0)->childCount(), 1);
        QSignalSpy jumps(&panel, &je::ProblemsPanel::locationActivated);
        emit tree->itemActivated(tree->topLevelItem(0)->child(0), 0);
        QCOMPARE(jumps.size(), 1);
        QCOMPARE(jumps.first(), (QVariantList{"b.py", 6, 4}));
        panel.setInspectionRunning(true);
        QCOMPARE(tree->topLevelItemCount(), 0);
        panel.setInspectionRunning(false);
        panel.setInspectionResults({{"b.py", {current}}});
        QTRY_COMPARE(tree->topLevelItemCount(), 1);
        panel.resetInspection();
        QCOMPARE(tree->topLevelItemCount(), 0);
    }

    void restartDoesNotPublishRetiredWorkAndFailuresAreVisible() {
        QTemporaryDir project;
        je::InspectionRunner runner;
        QSignalSpy done(&runner, &je::InspectionRunner::finished);
        auto request = requestFor(project.path());
        request.document = je::InspectionDocument{project.filePath("one.py"), "1 / 0"};
        QVERIFY(runner.start(request));
        runner.stop();
        QVERIFY(!runner.isRunning());
        QVERIFY(runner.start(request));
        request.document = je::InspectionDocument{project.filePath("two.py"), "2 / 0"};
        QVERIFY(runner.start(request));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        const auto report = done.takeFirst()[0].value<je::ProblemsByFile>();
        QCOMPARE(report.keys(), QStringList{request.document->path});
        request.python = project.filePath("missing.exe");
        QVERIFY(runner.start(request));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        QVERIFY(!done.takeFirst()[1].toStringList().isEmpty());
        QVERIFY(!runner.isRunning());
    }

    void cancellationFromReentrantStatusHandlersSuppressesOldResults() {
        QTemporaryDir project;
        auto request = requestFor(project.path());
        request.document = je::InspectionDocument{project.filePath("one.py"), "1 / 0"};
        je::InspectionRunner runner;
        QSignalSpy done(&runner, &je::InspectionRunner::finished);
        bool reentered = false;
        connect(&runner, &je::InspectionRunner::runningChanged, this, [&](bool running) {
            if (!running && !reentered) {
                reentered = true;
                QVERIFY(runner.start(request));
                runner.stop();
            }
        });
        QVERIFY(runner.start(request));
        QTRY_VERIFY_WITH_TIMEOUT(reentered, kTimeoutMs);
        QVERIFY(!runner.isRunning());
        QCOMPARE(done.size(), 0);
    }

    void pickRuleRunsUnsavedSourceAndRejectsStaleEdits_data() {
        QTest::addColumn<bool>("hasProject");
        QTest::newRow("project") << true;
        QTest::newRow("standalone") << false;
    }

    void pickRuleRunsUnsavedSourceAndRejectsStaleEdits() {
        QFETCH(bool, hasProject);
        QTemporaryDir project;
        QWidget owner;
        je::CodeEditor editor;
        const QString path = project.filePath("draft.py");
        editor.setFilePath(path);
        writeFile(path, "pass");
        editor.setPlainText(QString::fromUtf8("'🐍'; x = 4 / 0"));
        je::RefactorIntegration::Hooks hooks;
        hooks.currentEditor = [&] { return &editor; };
        hooks.interpreter = [] { return qEnvironmentVariable("JEDITOR_TEST_PYTHON"); };
        hooks.projectRoot = [&] { return hasProject ? project.path() : QString(); };
        je::ProblemsByFile report;
        int published = 0;
        hooks.showInspection = [&](const je::ProblemsByFile& result, const QStringList&) {
            report = result;
            ++published;
        };
        je::RefactorIntegration integration(&owner, hooks);
        QMenu menu;
        integration.addCodeActions(&menu);
        const auto run = findAction(menu, QKeySequence("Ctrl+Alt+Shift+I"));
        QVERIFY(run);
        QSignalSpy states(&integration, &je::RefactorIntegration::inspectionRunning);
        const auto select = [&] {
            run->trigger();
            auto* dialog = owner.findChild<QDialog*>();
            QVERIFY(dialog);
            auto* rules = dialog->findChild<QListWidget*>();
            auto* filter = dialog->findChild<QLineEdit*>();
            filter->setText("unused import");
            QVERIFY(rules->currentItem());
            QCOMPARE(rules->currentItem()->data(Qt::UserRole).toString(), QString("F401"));
            filter->setText("JE005");
            QVERIFY(rules->currentItem());
            QCOMPARE(rules->currentItem()->data(Qt::UserRole).toString(), QString("JE005"));
            QVERIFY(applyButton(dialog));
            applyButton(dialog)->click();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        };
        select();
        editor.insertPlainText("#");
        QCOMPARE(states.size(), 2);
        QCOMPARE(states.last().first().toBool(), false);
        editor.undo();
        select();
        QTRY_COMPARE_WITH_TIMEOUT(published, 1, kTimeoutMs);
        QCOMPARE(report.value(path).size(), 1);
        QCOMPARE(report.value(path).first().range.start, (je::LspPosition{0, 14}));
        const auto configure = findAction(menu, QKeySequence("Ctrl+Alt+Shift+H"));
        QVERIFY(configure);
        configure->trigger();
        auto* dialog = owner.findChild<QDialog*>();
        QVERIFY(dialog);
        auto* rules = dialog->findChild<QListWidget*>();
        auto rows = rules->findItems("JE005", Qt::MatchStartsWith);
        QCOMPARE(rows.size(), 1);
        rows.first()->setCheckState(Qt::Unchecked);
        QVERIFY(applyButton(dialog));
        applyButton(dialog)->click();
        QTRY_COMPARE_WITH_TIMEOUT(published, 2, kTimeoutMs);
        QVERIFY(report.isEmpty());
        QVERIFY(!je::fileInspections(project.path(), path).contains("JE005"));
    }

    void problemsNavigateToNotebookCellsAfterBackgroundLoad() {
        QTemporaryDir project;
        const auto path = project.filePath("sample.ipynb");
        const QByteArray code = R"nb({"nbformat":4,"nbformat_minor":5,"metadata":{},"cells":[
            {"cell_type":"code","source":"x = 0","metadata":{},"outputs":[],"execution_count":null},
            {"cell_type":"markdown","source":"# Header","metadata":{}},
            {"cell_type":"code","source":"# note\nx = 1","metadata":{},"outputs":[],"execution_count":null}]})nb";
        writeFile(path, code);
        je::InspectionRunner runner;
        QSignalSpy done(&runner, &je::InspectionRunner::finished);
        QVERIFY(runner.start(requestFor(project.path())));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, kTimeoutMs);
        const auto report = done.takeFirst()[0].value<je::ProblemsByFile>();
        QCOMPARE(report.value(path).size(), 1);
        QCOMPARE(report.value(path).first().notebookCell, 2);
        je::LspManager manager;
        je::ProblemsPanel panel(&manager);
        panel.setInspectionResults(report);
        auto* tree = panel.findChild<QTreeWidget*>();
        QTRY_COMPARE(tree->topLevelItemCount(), 1);
        QPointer<je::NotebookWindow> window;
        connect(&panel, &je::ProblemsPanel::notebookLocationActivated, this,
                [&](const QString& filename, int cell, int line, int column) {
                    window = je::NotebookWindow::open(filename, {});
                    window->goToCell(cell, line, column);
                });
        emit tree->itemActivated(tree->topLevelItem(0)->child(0), 0);
        QVERIFY(window);
        auto* cells = window->findChild<QListView*>();
        auto* editor = window->findChild<je::CodeEditor*>();
        QVERIFY(cells && editor);
        QTRY_COMPARE(cells->currentIndex().row(), 2);
        QCOMPARE(editor->textCursor().blockNumber(), 1);
        QVERIFY(window->close());
        QTRY_VERIFY(window.isNull());
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestInspections)
#include "test_inspections.moc"
