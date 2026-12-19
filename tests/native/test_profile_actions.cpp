#include "core/LargeFile.h"
#include "core/Settings.h"
#include "ui/ChartPanel.h"
#include "ui/ChartView.h"
#include "ui/CodeEditor.h"
#include "ui/MainWindow.h"
#include "ui/ProfilePanel.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 30000;

// 開啟專案會變更程序工作目錄。在 Windows 上必須先離開目錄，暫存專案才能回收。
// Opening a project changes the process directory. Leave it before Windows retires the fixture.
auto restoreWorkingDirectory() {
    return qScopeGuard([previous = QDir::currentPath()] { QDir::setCurrent(previous); });
}

QAction* action(je::MainWindow& window, const QString& title) {
    for (auto* item : window.findChildren<QAction*>()) {
        if (item->text().remove(u'&') == title) {
            return item;
        }
    }
    return nullptr;
}

bool write(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool hasModule(const QString& python, const QString& module) {
    QProcess probe;
    probe.start(python, {"-c", "import " + module});
    return probe.waitForFinished(kTimeoutMs) && probe.exitStatus() == QProcess::NormalExit && probe.exitCode() == 0;
}

void selectConfig(const QString& root, const je::RunConfig& config) {
    auto settings = je::openSettings();
    const auto configs = QJsonDocument(je::runConfigsToJson({config})).toJson(QJsonDocument::Compact);
    settings->setValue(je::projectKey(root, "runConfigs"), configs);
    settings->setValue(je::projectKey(root, "selectedRun"), config.name);
    settings->sync();
}

}  // namespace

class TestProfileActions : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(settings_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", settings_.path().toUtf8());
        python_ = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        auto settings = je::openSettings();
        settings->setValue("run/interpreter", python_);
        settings->setValue("run/showPlots", false);
        settings->setValue(QLatin1StringView(je::settings_keys::kGitExecutable), settings_.filePath("missing-git"));
        settings->setValue("lsp/python", "missing-language-server-for-profiling-tests");
        settings->setValue("linter/python", "none");
        settings->sync();
    }

    void profileUsesSavedConfigAndWaitsForAllWrites() {
        if (!QFileInfo::exists(python_)) {
            QSKIP("no test interpreter");
        }
        QTemporaryDir project, other;
        const auto restore = restoreWorkingDirectory();
        const auto target = project.filePath("program.py");
        const auto data = project.filePath("inputs.txt");
        QVERIFY(write(target, "raise SystemExit(1)\n"));
        QVERIFY(write(data, "stale\n"));
        je::RunConfig config = je::configForFile(target);
        config.parameters = "--check";
        config.environment = "EXPECTED_HEADER=current";
        selectConfig(project.path(), config);
        je::MainWindow window;
        auto* profile = action(window, "Profile");
        auto* lift = action(window, "Open as Editor Tab");
        auto* show = action(window, "Show Profiler");
        QVERIFY(profile && lift && show);
        window.openProject(project.path());
        auto* script = window.openFile(target);
        QVERIFY(script);
        script->replaceAllText("import sys, os\n"
                               "assert sys.argv[1:] == ['--check']\n"
                               "def calculate():\n"
                               "    with open('inputs.txt') as data: return data.readline().strip()\n"
                               "assert calculate() == os.environ['EXPECTED_HEADER']\n"
                               "with open('runs','a') as out: out.write('x')\n");
        auto* inputs = window.openFile(data);
        QVERIFY(inputs);
        inputs->replaceAllText(QStringLiteral("current\n") + QStringLiteral("001,002\n").repeated(je::kBackgroundFileBytes / 8));
        QSignalSpy saves(inputs, &je::CodeEditor::saveFinished);
        QVERIFY(!window.findChild<je::ProfilePanel*>());
        profile->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(saves.size(), 1, kTimeoutMs);
        QVERIFY(saves.first().at(0).toBool());
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<je::ProfileSession*>(), kTimeoutMs);
        auto* session = window.findChild<je::ProfileSession*>();
        QTRY_VERIFY_WITH_TIMEOUT(!session->active(), kTimeoutMs);
        QVERIFY2(session->state() == je::ProfileSession::State::Finished, qPrintable(session->error()));
        QCOMPARE(read(project.filePath("runs")), "x");
        auto* panel = window.findChild<je::ProfilePanel*>();
        auto* tabs = window.findChild<QTabWidget*>("EditorTabs");
        QVERIFY(panel && tabs);
        lift->trigger();
        show->trigger();
        QCOMPARE(tabs->currentWidget(), panel);
        QCOMPARE(window.findChildren<je::ProfilePanel*>().size(), 1);
        auto* table = panel->findChild<QTableView*>("profileFunctions");
        QVERIFY(table);
        QTRY_VERIFY(table->model()->rowCount() > 0);
        const auto matches = table->model()->match(table->model()->index(0, 0), Qt::DisplayRole, "calculate", 1, Qt::MatchExactly);
        QVERIFY(!matches.isEmpty());
        table->activated(matches.first());
        QCOMPARE(script->textCursor().blockNumber(), 2);
        window.openProject(other.path());
        QVERIFY(!window.findChild<je::ProfileSession*>());
    }

    void benchmarkNeedsExplicitConsentAndRejectsAProjectSwitch() {
        if (!QFileInfo::exists(python_)) {
            QSKIP("no test interpreter");
        }
        QTemporaryDir project, other;
        const auto restore = restoreWorkingDirectory();
        const auto script = project.filePath("work.py");
        const auto marker = project.filePath("runs");
        QVERIFY(write(script, "with open('runs', 'a') as out: out.write('x')\n"));
        je::MainWindow window;
        auto* benchmark = action(window, "Benchmark…");
        QVERIFY(benchmark);
        window.openProject(project.path());
        QVERIFY(window.openFile(script));
        const auto prompt = [&] { return window.findChild<QDialog*>("benchmarkConfirmation"); };
        benchmark->trigger();
        QPointer<QDialog> first = prompt();
        QVERIFY(first);
        QVERIFY(read(marker).isEmpty());
        auto* buttons = first->findChild<QDialogButtonBox*>();
        QVERIFY(buttons && buttons->button(QDialogButtonBox::Cancel)->isDefault());
        first->reject();
        QTRY_VERIFY(!first);
        QVERIFY(!window.findChild<je::ProfileSession*>());
        benchmark->trigger();
        QPointer<QDialog> pending = prompt();
        QVERIFY(pending);
        window.openProject(other.path());
        QTRY_VERIFY(!pending);
        QVERIFY(read(marker).isEmpty());
        window.openProject(project.path());
        QVERIFY(window.openFile(script));
        benchmark->trigger();
        auto* confirmation = prompt();
        QVERIFY(confirmation);
        auto* runs = confirmation->findChild<QSpinBox*>();
        auto* accept = confirmation->findChild<QPushButton*>("runBenchmark");
        auto* warning = confirmation->findChild<QLabel*>("benchmarkWarning");
        QVERIFY(runs && accept && warning);
        QCOMPARE(runs->minimum(), je::kMinBenchmarkRuns);
        QCOMPARE(runs->maximum(), je::kMaxBenchmarkRuns);
        runs->setValue(2);
        QVERIFY(accept->text().contains("2"));
        QVERIFY(warning->text().contains("2") && warning->text().contains("side effects"));
        QVERIFY(read(marker).isEmpty());
        accept->click();
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<je::ProfileSession*>(), kTimeoutMs);
        auto* session = window.findChild<je::ProfileSession*>();
        QTRY_VERIFY_WITH_TIMEOUT(!session->active(), kTimeoutMs);
        QCOMPARE(session->state(), je::ProfileSession::State::Finished);
        QCOMPARE(session->samples().size(), 2);
        QCOMPARE(read(marker), "xx");
    }

    void chooseProfilerAndOfferMissingPackage() {
        if (!QFileInfo::exists(python_)) {
            QSKIP("no test interpreter");
        }
        QTemporaryDir project;
        const auto restore = restoreWorkingDirectory();
        const auto reset = qScopeGuard([] { je::openSettings()->remove("profile/profiler"); });
        const auto target = project.filePath("sampled.py");
        QVERIFY(write(target, "def work(): return sum(range(1000))\nwork()\n"));
        je::MainWindow window;
        auto* menu = window.findChild<QMenu*>("profilerChoice");
        auto* profile = action(window, "Profile");
        QVERIFY(menu && profile);
        const auto choices = menu->actions();
        QCOMPARE(choices.size(), 4);
        QVERIFY(choices.first()->isChecked());
        auto* sampled = choices.last();
        QCOMPARE(sampled->data().toString(), "pyinstrument");
        sampled->trigger();
        QVERIFY(sampled->isChecked() && !choices.first()->isChecked());
        QCOMPARE(je::openSettings()->value("profile/profiler").toString(), "pyinstrument");
        window.openProject(project.path());
        QVERIFY(window.openFile(target));
        profile->trigger();
        // 測試直譯器沒有 pyinstrument 時，必須先詢問，改用 cProfile 後才執行。
        // Without pyinstrument the window must ask first, and runs only after choosing cProfile.
        const bool installed = hasModule(python_, "pyinstrument");
        if (!installed) {
            QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QMessageBox*>("profilerInstall"), kTimeoutMs);
            auto* box = window.findChild<QMessageBox*>("profilerInstall");
            QAbstractButton* builtin = nullptr;
            for (auto* button : box->buttons()) {
                if (button->text() == "Use cProfile") {
                    builtin = button;
                }
            }
            QVERIFY(builtin);
            QVERIFY(!window.findChild<je::ProfileSession*>());
            builtin->click();
        }
        QTRY_VERIFY_WITH_TIMEOUT(window.findChild<je::ProfileSession*>(), kTimeoutMs);
        auto* session = window.findChild<je::ProfileSession*>();
        QTRY_VERIFY_WITH_TIMEOUT(!session->active(), kTimeoutMs);
        QVERIFY2(session->state() == je::ProfileSession::State::Finished, qPrintable(session->error()));
        QCOMPARE(session->report().profiler, installed ? je::ProfilerKind::Pyinstrument : je::ProfilerKind::CProfile);
    }

    void chartSelectedDataAndReuseLiftedPanel() {
        QTemporaryDir project, other;
        const auto restore = restoreWorkingDirectory();
        const auto source = project.filePath("notes.txt");
        QVERIFY(write(source, "Notes\ntrial,seconds\n1,2\n2,4\n"));
        je::MainWindow window;
        auto* charts = action(window, "Charts");
        auto* lift = action(window, "Open as Editor Tab");
        QVERIFY(charts && lift);
        window.openProject(project.path());
        auto* editor = window.openFile(source);
        QVERIFY(editor);
        QTextCursor selection(editor->document()->findBlockByNumber(1));
        selection.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        editor->setTextCursor(selection);
        charts->trigger();
        auto* panel = window.findChild<je::ChartPanel*>();
        QVERIFY(panel);
        auto* chart = panel->findChild<je::ChartView*>();
        QVERIFY(chart);
        QTRY_COMPARE(chart->series().points.size(), 2);
        QCOMPARE(chart->series().points.last().y, 4);
        lift->trigger();
        charts->trigger();
        QCOMPARE(window.findChildren<je::ChartPanel*>().size(), 1);
        QCOMPARE(window.findChild<QTabWidget*>("EditorTabs")->currentWidget(), panel);
        window.openProject(other.path());
        QVERIFY(chart->series().points.isEmpty());
    }

    void rejectShellConfiguration() {
        QTemporaryDir project;
        const auto restore = restoreWorkingDirectory();
        je::RunConfig shell;
        shell.kind = je::RunConfig::Kind::Shell;
        shell.name = "shell";
        selectConfig(project.path(), shell);
        je::MainWindow window;
        window.openProject(project.path());
        for (const auto& title : {"Profile", "Benchmark…"}) {
            auto* command = action(window, title);
            QVERIFY(command);
            command->trigger();
            QVERIFY(window.statusBar()->currentMessage().contains("Python"));
            QVERIFY(!window.findChild<je::ProfilePanel*>());
            QVERIFY(!window.findChild<QDialog*>("benchmarkConfirmation"));
        }
    }

private:
    QTemporaryDir settings_;
    QString python_;
};

QTEST_MAIN(TestProfileActions)
#include "test_profile_actions.moc"
