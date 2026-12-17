// MainWindow 的專案生命週期：歡迎畫面、新專案、關閉專案、覆蓋率執行與除錯的補充動作。
// The project lifecycle of MainWindow: the welcome screen, new and closed projects, runs with
// coverage and the remaining debugger actions.

#include "ui/MainWindow.h"

#include "core/FileIndex.h"
#include "core/LspTypes.h"
#include "core/Packages.h"
#include "core/ProjectLifecycle.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/CoveragePanel.h"
#include "ui/DebugSession.h"
#include "ui/EditorSplit.h"
#include "ui/FindBar.h"
#include "ui/GitExtras.h"
#include "ui/GitIntegration.h"
#include "ui/LspManager.h"
#include "ui/NewProjectDialog.h"
#include "ui/PythonDiscovery.h"
#include "ui/RunPanel.h"
#include "ui/Theme.h"
#include "ui/WelcomePage.h"

#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QLayout>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QStandardPaths>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolBar>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kCoverageBarWidth = 3;
const QString kCoverageSuffix = QStringLiteral(" (coverage)");

QColor coverageColour(CoverageMark mark) {
    const Theme& theme = currentTheme();
    switch (mark) {
    case CoverageMark::Covered:
        return theme.vcsAdded;
    case CoverageMark::Missing:
        return theme.errorUnderline;
    case CoverageMark::Partial:
        return theme.warningUnderline;
    case CoverageMark::None:
        break;
    }
    return {};
}

}  // namespace

void MainWindow::createProjectLifecycle() {
    welcome_ = new WelcomePage(centralWidget());
    // 伸展比例 1：歡迎畫面出現時要佔滿整個中央區 / Stretch 1: the welcome screen fills the whole centre when shown.
    static_cast<QVBoxLayout*>(centralWidget()->layout())->addWidget(welcome_, 1);
    welcome_->hide();
    connect(welcome_, &WelcomePage::openProjectRequested, this, [this](const QString& root, bool newWindow) {
        if (!newWindow) {
            openProject(root);
            return;
        }
        auto* window = new MainWindow;
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->resize(size());
        window->openProject(root);
        window->show();
    });
    connect(welcome_, &WelcomePage::newProjectRequested, this, &MainWindow::newProject);
    connect(welcome_, &WelcomePage::openFolderRequested, this, [this] { openFolderDialog(); });
    connect(welcome_, &WelcomePage::cloneRequested, this, [this] { git_->extras()->cloneRepository(); });
    connect(welcome_, &WelcomePage::settingsRequested, this, [this](const QString& page) { showSettings(page); });
    connect(welcome_, &WelcomePage::downloadPythonRequested, this, &MainWindow::downloadPython);
    // 搜尋結果出來才決定要不要顯示下載提示 / The download notice waits for the search results.
    connect(&PythonDiscovery::instance(), &PythonDiscovery::updated, welcome_, [this] {
        welcome_->setPythonMissing(PythonDiscovery::instance().interpreters().isEmpty());
    });
    coveragePanel_ = new CoveragePanel(this);
    bottomTabs_->addTab(coveragePanel_, tr("Coverage"));
    connect(coveragePanel_, &CoveragePanel::fileActivated, this, [this](const QString& path) { openFile(path); });
    connect(run_, &RunPanel::runFinished, this, &MainWindow::onCoverageRunFinished);
}

void MainWindow::addProjectLifecycleActions(QMenu* file) {
    addAction(file, tr("New Project…"), QKeySequence(), [this] { newProject(); });
    addAction(file, tr("Close Project"), QKeySequence(), [this] { closeProject(); });
}

void MainWindow::addCoverageActions(QMenu* runMenu) {
    addAction(runMenu, tr("Run with Coverage"), QKeySequence(), [this] { runSelectedWithCoverage(); });
    addAction(runMenu, tr("Show Code Coverage Data"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_F6), [this] {
        showCoverage_ = !showCoverage_ && !coverageMarks_.isEmpty();
        if (showCoverage_) {
            showBottomPanel(coveragePanel_);
        }
        for (CodeEditor* editor : editors()) {
            editor->update();
        }
    });
    // debugpy 的 stepIn／next 沒有逐次忽略 justMyCode 的選項：Force 版本做一般的逐步執行
    // debugpy's stepIn and next have no per-request justMyCode override: the Force variants step normally.
    QAction* forceInto = addAction(runMenu, tr("Force Step Into"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_F7),
                                   [this] { debugSession_->stepInto(); });
    QAction* forceOver = addAction(runMenu, tr("Force Step Over"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_F8),
                                   [this] { debugSession_->stepOver(); });
    const auto update = [this, forceInto, forceOver] {
        forceInto->setEnabled(debugSession_->isPaused());
        forceOver->setEnabled(debugSession_->isPaused());
    };
    connect(debugSession_, &DebugSession::stateChanged, this, update);
    update();
}

void MainWindow::addCoverageToolbarAction(QToolBar* toolbar, QAction* before) {
    // 執行圖示加一個盾形的覆蓋標記 / The run icon with a shield-like coverage mark.
    constexpr int kIconSize = 64;
    QPixmap pixmap(kIconSize, kIconSize);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(currentTheme().vcsAdded);
    painter.drawPolygon(QPolygonF({QPointF(12, 10), QPointF(44, 32), QPointF(12, 54)}));
    painter.setBrush(currentTheme().warningUnderline);
    painter.drawEllipse(QRectF(38, 38, 22, 22));
    painter.end();
    auto* action = new QAction(QIcon(pixmap), tr("Run with Coverage"), toolbar);
    connect(action, &QAction::triggered, this, [this] { runSelectedWithCoverage(); });
    toolbar->insertAction(before, action);
}

void MainWindow::showWelcome() {
    if (welcome_ == nullptr || welcome_->isVisible()) {
        return;
    }
    // 歡迎畫面時收起所有工具視窗；版面記下來，開專案時還原
    // The welcome screen hides every tool window; the layout is kept and restored on opening a project.
    welcomeState_ = saveState();
    PythonDiscovery::instance().ensureScanned();
    welcome_->setPythonMissing(PythonDiscovery::instance().hasScanned() && PythonDiscovery::instance().interpreters().isEmpty());
    for (QDockWidget* dock : findChildren<QDockWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
        dock->hide();
    }
    for (QToolBar* toolbar : findChildren<QToolBar*>(QString(), Qt::FindDirectChildrenOnly)) {
        toolbar->hide();
    }
    tabs_->hide();
    findBar_->hide();
    // 分割編輯器把分頁放在自己的容器裡；容器不收起來會佔掉上半部
    // Split editors keep the tabs in a container of their own, which would take the top half if left shown.
    if (split_ != nullptr) {
        split_->splitter()->hide();
    }
    welcome_->refresh();
    welcome_->show();
    setWindowTitle(tr("Welcome to JEditor Native"));
}

void MainWindow::hideWelcome() {
    if (welcome_ == nullptr || !welcome_->isVisible()) {
        return;
    }
    welcome_->hide();
    if (split_ != nullptr) {
        split_->splitter()->show();
    }
    tabs_->show();
    if (!welcomeState_.isEmpty()) {
        restoreState(welcomeState_);
    }
    for (QToolBar* toolbar : findChildren<QToolBar*>(QString(), Qt::FindDirectChildrenOnly)) {
        toolbar->show();
    }
    welcomeState_.clear();
}

QByteArray MainWindow::layoutToSave() const {
    return welcome_ != nullptr && welcome_->isVisible() && !welcomeState_.isEmpty() ? welcomeState_ : saveState();
}

bool MainWindow::shouldOpenLastProject(const QString& root) const {
    return shouldOpenAsProject(root, QCoreApplication::applicationDirPath());
}

void MainWindow::closeProject() {
    if (projectRoot_.isEmpty()) {
        showWelcome();
        return;
    }
    if (!confirmClose(editors(), [this] { closeProject(); })) {
        return;
    }
    saveProjectSession();
    debugSession_->stop();
    saveBreakpoints();
    closeTabs(editors());
    // 關掉專案就停掉它的語言伺服器，不留在背景吃記憶體 / Closing a project stops its language servers.
    lsp_->setProjectRoot(QString());
    projectRoot_.clear();
    fileIndex_->rebuild({});
    showWelcome();
}

void MainWindow::newProject() {
    NewProjectDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted || dialog.projectPath().isEmpty()) {
        return;
    }
    requestOpenProject(dialog.projectPath());
}

void MainWindow::attachCoverage(CodeEditor* editor) {
    editor->addGutterPainter([this, editor](QPainter& painter, int line, const QRect& cell) {
        if (!showCoverage_ || coverageMarks_.isEmpty()) {
            return;
        }
        // 路徑鍵只在檔案換了路徑時重算 / The path key is only recomputed when the file's path changes.
        if (editor->filePath() != coverageKeyPath_) {
            coverageKeyPath_ = editor->filePath();
            coverageKey_ = pathKey(coverageKeyPath_);
        }
        const auto it = coverageMarks_.constFind(coverageKey_);
        if (it == coverageMarks_.constEnd() || line >= it->size()) {
            return;
        }
        const QColor colour = coverageColour(it->at(line));
        if (colour.isValid()) {
            painter.fillRect(cell.left(), cell.top(), kCoverageBarWidth, cell.height(), colour);
        }
    });
}

void MainWindow::runSelectedWithCoverage() {
    if (const std::optional<RunConfig> config = selectedRunConfig()) {
        runWithCoverage(*config);
    } else {
        statusBar()->showMessage(tr("Open a Python file or choose a run configuration"), kStatusMessageMs);
    }
}

void MainWindow::runWithCoverage(const RunConfig& config) {
    if (config.kind == RunConfig::Kind::Shell) {
        statusBar()->showMessage(tr("Shell scripts support Run only. Choose a Python configuration for debugging or coverage."),
                                 kStatusMessageMs);
        return;
    }
    if (!saveAll([this, config] { runWithCoverage(config); })) {
        return;
    }
    const std::optional<RunCommand> command = commandFor(config);
    if (!command) {
        return;
    }
    // 先確認 coverage.py 裝了；沒有就問要不要裝，裝好再跑
    // Check coverage.py is installed first; when it is not, offer to install it and run afterwards.
    auto* probe = new QProcess(this);
    connect(probe, &QProcess::finished, this, [this, probe, config, command](int exitCode) {
        probe->deleteLater();
        if (exitCode == 0) {
            startCoverageRun(config, *command);
            return;
        }
        const auto answer = QMessageBox::question(
            this, tr("Run with Coverage"),
            tr("Coverage needs the coverage package, which is not installed for\n%1\n\nInstall it now?")
                .arg(QDir::toNativeSeparators(command->program)));
        if (answer == QMessageBox::Yes) {
            installPythonPackage(command->program, QStringLiteral("coverage"), [this, config, command] {
                startCoverageRun(config, *command);
            });
        }
    });
    probe->start(command->program, {QStringLiteral("-c"), QStringLiteral("import coverage")});
}

void MainWindow::startCoverageRun(const RunConfig& config, const RunCommand& command) {
    if (!coverageDirectory_) {
        coverageDirectory_ = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/jeditor-coverage-XXXXXX"));
    }
    const QString title = config.name + kCoverageSuffix;
    PendingCoverage pending{title, command.program, coverageDirectory_->filePath(QStringLiteral(".coverage")),
                            command.workingDirectory};
    QFile::remove(pending.dataFile);
    pendingCoverage_ = pending;
    showBottomPanel(run_);
    run_->run(title, withCoverage(config, command, pending.dataFile));
}

void MainWindow::onCoverageRunFinished(const QString& title) {
    if (!pendingCoverage_ || pendingCoverage_->title != title) {
        return;
    }
    const PendingCoverage pending = *pendingCoverage_;
    pendingCoverage_.reset();
    const QString json = coverageDirectory_->filePath(QStringLiteral("coverage.json"));
    QFile::remove(json);
    auto* report = new QProcess(this);
    report->setWorkingDirectory(pending.root);
    connect(report, &QProcess::finished, this, [this, report, pending, json](int exitCode) {
        report->deleteLater();
        QFile file(json);
        if (exitCode != 0 || !file.open(QIODevice::ReadOnly)) {
            appendLog(QString::fromLocal8Bit(report->readAllStandardError()));
            statusBar()->showMessage(tr("No coverage data was collected"), kStatusMessageMs);
            return;
        }
        showCoverageReport(parseCoverageJson(file.readAll(), pending.root), pending);
    });
    report->start(pending.python, coverageJsonArguments(pending.dataFile, json));
}

void MainWindow::showCoverageReport(const CoverageReport& report, const PendingCoverage& pending) {
    coverageMarks_.clear();
    for (const FileCoverage& file : report.files) {
        int lastLine = 0;
        for (const QSet<int>* lines : {&file.executed, &file.missing, &file.partial}) {
            for (const int line : *lines) {
                lastLine = std::max(lastLine, line);
            }
        }
        coverageMarks_.insert(pathKey(file.path), coverageMarks(file, lastLine));
    }
    coverageKeyPath_.clear();
    showCoverage_ = true;
    coveragePanel_->setReport(report, projectRoot_.isEmpty() ? pending.root : projectRoot_,
                              pending.title.chopped(kCoverageSuffix.size()));
    showBottomPanel(coveragePanel_);
    for (CodeEditor* editor : editors()) {
        editor->update();
    }
}

void MainWindow::installPythonPackage(const QString& python, const QString& package, const std::function<void()>& done) {
    // uv 建的虛擬環境沒有 pip：這時改用 uv 安裝 / A venv made by uv has no pip: then uv installs it.
    const QStringList command = packageCommand(python, {QStringLiteral("install"), package}, interpreterHasPip(python),
                                               QStandardPaths::findExecutable(QStringLiteral("uv")));
    auto* process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::readyReadStandardOutput, this,
            [this, process] { appendLog(QString::fromUtf8(process->readAllStandardOutput())); });
    connect(process, &QProcess::finished, this, [this, process, package, done](int exitCode, QProcess::ExitStatus status) {
        process->deleteLater();
        if (status != QProcess::NormalExit || exitCode != 0) {
            QMessageBox::warning(this, tr("Install Package"), tr("Installing %1 failed. See the Log panel for details.").arg(package));
            return;
        }
        statusBar()->showMessage(tr("%1 installed").arg(package), kStatusMessageMs);
        done();
    });
    appendLog(tr("Installing %1: %2").arg(package, command.join(u' ')));
    process->start(command.first(), command.mid(1));
}

}  // namespace je
