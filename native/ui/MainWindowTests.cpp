// MainWindow 的測試執行器、行號區右鍵選單與除錯的進階選項（附加、停用中斷點、例外中斷點）。
// MainWindow's test runner, gutter context menu and debugger extras (attach, mute, exception breakpoints).

#include "core/BreakpointStore.h"
#include "core/Settings.h"
#include "ui/BreakpointDialog.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/CodeEditor.h"
#include "ui/CoveragePanel.h"
#include "ui/ReviewPanel.h"
#include "ui/RunPanel.h"
#include "ui/GitExtras.h"
#include "ui/GitIntegration.h"
#include "ui/MainWindow.h"
#include "ui/TestsPanel.h"
#include "ui/SharedDebug.h"
#include "ui/SequenceRuns.h"
#include "ui/DebugPanel.h"

#include <QAction>
#include <QFileInfo>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QStatusBar>

namespace je {

namespace {

constexpr int kDefaultDebugPort = 5678;
constexpr int kMessageMs = 8000;
constexpr char kExceptionFiltersKey[] = "debug/exceptionFilters";
constexpr char kRaisedFilter[] = "raised";
constexpr char kUncaughtFilter[] = "uncaught";

}  // namespace

void MainWindow::createTestsPanel() {
    tests_ = new TestsPanel(this);
    connect(tests_->sequences(), &SequenceRuns::draftRequested, this, [this](int session, const QString& text, bool split) {
        handoffDialog()->addSequence(session, text, split);
    });
    tests_->sequences()->referencedBy = [this](int session) {
        return handoff_ ? handoff_->sequenceReferences(session) : QStringList{};
    };
    connect(tests_->sequences(), &SequenceRuns::invalidated, this, [this] {
        if (handoff_) handoff_->invalidateTeamReview();
    });
    connect(tests_, &TestsPanel::draftRequested, this,
            [this](int session, const QList<TestCaseResult>& failures) { handoffDialog()->addFailures(session, failures); });
    tests_->setBeforeRemoteRun([this](const RemoteHost& host, const std::function<void(bool)>& done) { saveAndUpload(host, done); });
    connect(tests_, &TestsPanel::locationActivated, this,
            [this](const QString& path, int line, int column) { openLocation(path, {line, column}); });
    connect(tests_, &TestsPanel::debugRequested, this, &MainWindow::debugTest);
    connect(tests_, &TestsPanel::sendRequested, this, &MainWindow::sendToAgent);
    connect(tests_, &TestsPanel::sessionSettled, this, &MainWindow::recordTests);
}

void MainWindow::debugTest(const RunCommand& command) {
    const auto occupied = [this] {
        if (!sharedDebug_->isActive()) {
            return false;
        }
        showBottomPanel(debugPanel_);
        statusBar()->showMessage(sharedDebug_->clientControls() ? tr("A client is debugging. Take over or finish that session first.")
                                                                : tr("Finish your current debug session first."), kMessageMs);
        return true;
    };
    if (occupied()) {
        return;
    }
    const auto start = [this, command, occupied, project = projectRoot_](bool ready) {
        if (ready && project == projectRoot_ && !occupied()) {
            RunConfig config;
            config.kind = RunConfig::Kind::Pytest;
            DebugLaunch launch = debugLaunch(config, command);
            launch.exceptionFilters = failureFilters();
            startDebugging(launch);
        }
    };
    if (command.remote) {
        saveAndUpload(*command.remote, start);
    } else if (saveAll([start] { start(true); })) {
        start(true);
    }
}

RunConfig MainWindow::testConfig(const QString& target) {
    // 照 Settings › Python Integrated Tools 的預設測試執行器：自動偵測（有 pytest 用 pytest，否則 unittest）、pytest 或
    // unittest；原本固定用 pytest，沒裝 pytest 的專案就跑不了測試
    // Follow the default test runner in Settings › Python Integrated Tools: autodetect (pytest when installed, else
    // unittest), pytest or unittest. A fixed pytest left projects without pytest unable to run their tests.
    const QString runner = openSettings()
                               ->value(QLatin1StringView(settings_keys::kDefaultTestRunner),
                                       QString::fromLatin1(settings_defaults::kTestRunner))
                               .toString();
    RunConfig config;
    config.kind = runner == runKindName(RunConfig::Kind::Pytest)     ? RunConfig::Kind::Pytest
                  : runner == runKindName(RunConfig::Kind::Unittest) ? RunConfig::Kind::Unittest
                                                                     : RunConfig::Kind::Tests;
    config.name = config.kind == RunConfig::Kind::Pytest ? tr("pytest in %1").arg(QFileInfo(target).fileName())
                                                         : tr("Tests in %1").arg(QFileInfo(target).fileName());
    config.target = target;
    return config;
}

void MainWindow::runTests(const QString& path) {
    runConfig(testConfig(path));
}

void MainWindow::runPytest(const QString& title, const RunCommand& command) {
    showBottomPanel(tests_);
    tests_->run(title, command);
}

void MainWindow::addTestActions(QMenu* runMenu) {
    tests_->setSharedDebug(sharedDebug_);
    tests_->setCaseCoverage(coveragePanel_, run_, [this] {
        return review_ && !review_->isLoading() ? &review_->review() : nullptr;
    }, [this](const QString& path) { return reviewedPath(path); });
    connect(tests_, &TestsPanel::debugLineRequested, this, [this](const RunCommand& command, const QString& path, int line) {
        if (sharedDebug_->isActive()) {
            showBottomPanel(debugPanel_);
            statusBar()->showMessage(sharedDebug_->clientControls() ? tr("A client is debugging. Take over or finish that session first.")
                                                                    : tr("Finish your current debug session first."), kMessageMs);
            return;
        }
        if (breakpoints_->isMuted() || !unsavedNote().isEmpty()) {
            statusBar()->showMessage(tr("Save changes and enable breakpoints first"), kMessageMs);
            return;
        }
        if (!breakpoints_->contains(path, line)) {
            breakpoints_->toggle(path, line);
        }
        openLocation(path, {line, 0});
        debugTest(command);
    });
    addAction(runMenu, tr("Run Tests in Current File"), QKeySequence(), [this] {
        if (CodeEditor* editor = currentEditor(); editor != nullptr && !editor->filePath().isEmpty()) {
            runTests(editor->filePath());
        }
    });
    addAction(runMenu, tr("Run All Tests in Project"), QKeySequence(), [this] { runTests(projectRoot_); });
}

void MainWindow::addDebugExtras(QMenu* runMenu) {
    addAction(runMenu, tr("Attach to debugpy…"), QKeySequence(), [this] { attachDebugger(); });
    QAction* mute = addAction(runMenu, tr("Mute Breakpoints"), QKeySequence(), [this] { breakpoints_->setMuted(!breakpoints_->isMuted()); });
    mute->setCheckable(true);
    connect(breakpoints_, &BreakpointStore::mutedChanged, mute, &QAction::setChecked);
    QMenu* exceptions = runMenu->addMenu(tr("Exception Breakpoints"));
    const QStringList saved = openSettings()
                                  ->value(QLatin1StringView(kExceptionFiltersKey), QStringList{QLatin1StringView(kUncaughtFilter)})
                                  .toStringList();
    debugSession_->setExceptionFilters(saved);
    for (const auto& [filter, text] : {std::pair{kRaisedFilter, tr("Stop on Raised Exceptions")},
                                       std::pair{kUncaughtFilter, tr("Stop on Uncaught Exceptions")}}) {
        QAction* action = exceptions->addAction(text);
        action->setCheckable(true);
        action->setChecked(saved.contains(QLatin1StringView(filter)));
        const QString name = QLatin1StringView(filter);
        connect(action, &QAction::toggled, this, [this, name](bool on) {
            QStringList filters = debugSession_->exceptionFilters();
            filters.removeAll(name);
            if (on) {
                filters.append(name);
            }
            debugSession_->setExceptionFilters(filters);
            openSettings()->setValue(QLatin1StringView(kExceptionFiltersKey), filters);
        });
    }
}

void MainWindow::attachDebugger() {
    // 對方要先以 python -m debugpy --listen host:port 啟動 / The program must run under python -m debugpy --listen host:port.
    bool accepted = false;
    const QString address = QInputDialog::getText(this, tr("Attach to debugpy"),
                                                  tr("Host and port of a program started with python -m debugpy --listen:"),
                                                  QLineEdit::Normal, QStringLiteral("127.0.0.1:%1").arg(kDefaultDebugPort), &accepted)
                                .trimmed();
    if (!accepted || address.isEmpty()) {
        return;
    }
    DebugLaunch launch;
    launch.python = projectInterpreter();
    launch.attachHost = address.contains(u':') ? address.section(u':', 0, -2) : QStringLiteral("127.0.0.1");
    launch.attachPort = address.section(u':', -1).toInt();
    launch.workingDirectory = projectRoot_;
    if (launch.attachPort <= 0 || launch.python.isEmpty()) {
        QMessageBox::warning(this, tr("Attach to debugpy"), tr("Give a port, and make sure the project has a Python interpreter."));
        return;
    }
    startDebugging(launch);
}

void MainWindow::showGutterMenu(CodeEditor* editor, int line, const QPoint& globalPos) {
    QMenu menu(this);
    const QString path = editor->filePath();
    const bool hasBreakpoint = breakpoints_->contains(path, line);
    menu.addAction(hasBreakpoint ? tr("Remove Breakpoint") : tr("Add Breakpoint"), this,
                   [this, path, line] { breakpoints_->toggle(path, line); });
    if (hasBreakpoint) {
        menu.addAction(tr("Edit Breakpoint…"), this, [this, path, line] {
            BreakpointDialog dialog(QStringLiteral("%1:%2").arg(QFileInfo(path).fileName()).arg(line + 1),
                                    breakpoints_->options(path, line), this);
            if (dialog.exec() == QDialog::Accepted) {
                breakpoints_->setOptions(path, line, dialog.options());
            }
        });
    }
    QAction* mute = menu.addAction(tr("Mute Breakpoints"), this, [this] { breakpoints_->setMuted(!breakpoints_->isMuted()); });
    mute->setCheckable(true);
    mute->setChecked(breakpoints_->isMuted());
    menu.addSeparator();
    QAction* annotate = menu.addAction(tr("Annotate with Git Blame"), this, [this, editor] { git_->extras()->toggleAnnotations(editor); });
    annotate->setCheckable(true);
    annotate->setChecked(editor->hasAnnotations());
    menu.addAction(tr("Rollback Lines"), this, [this, editor, line] { git_->extras()->rollbackLines(editor, line); });
    menu.exec(globalPos);
}

}  // namespace je
