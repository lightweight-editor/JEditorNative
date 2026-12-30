// MainWindow 的 Run Anything（連按兩下 Ctrl）：執行設定、Python 指令與其他命令列都在 Run 視窗跑，
// 停止與重新執行照常可用。
// MainWindow's Run Anything (double Ctrl): configurations, Python commands and any other command line
// run in the Run window, where Stop and Rerun work as usual.

#include "core/FileIndex.h"
#include "core/Interpreter.h"
#include "core/PluginCommands.h"
#include "core/RunAnything.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"
#include "ui/CodeEditor.h"
#include "ui/DoubleTapFilter.h"
#include "ui/MainWindow.h"
#include "ui/PythonDiscovery.h"
#include "ui/RunAnythingPopup.h"
#include "ui/RunJobs.h"
#include "ui/RunPanel.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QKeySequence>
#include <QMenu>
#include <QStatusBar>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr char kRecentKey[] = "runAnythingRecent";
constexpr char kPackageJson[] = "package.json";
// package.json 正常只有幾 KB；上限避免讀進意外的大檔 / package.json is normally a few KB; the cap skips an unexpected huge file.
constexpr qint64 kMaxPackageJsonBytes = 1024 * 1024;

// 永不解構，QApplication 結束時清空並短暫等待（見 core/WorkerPools）
// Never destroyed; drained briefly when QApplication ends (see core/WorkerPools).
QThreadPool* runAnythingPool() {
    static QThreadPool* const pool = createWorkerPool(1);
    return pool;
}

QStringList pathExtensions() {
#ifdef Q_OS_WIN
    return qEnvironmentVariable("PATHEXT", QStringLiteral(".COM;.EXE;.BAT;.CMD")).split(u';', Qt::SkipEmptyParts);
#else
    return {};
#endif
}

struct ExternalLaunch {
    RunCommand command;
    QString missingProgram;
    QString error;
    bool needsPython = false;
};

// 在工作執行緒找程式（PATH 與專案的虛擬環境）；批次檔交給 planLaunch，不經 shell 拼字串。
// Find the program on a worker (PATH and the project's virtual environments); batch files go through
// planLaunch, never a shell-built string.
ExternalLaunch prepareExternal(const RunAnythingCommand& parsed, const QString& folder, const QString& root,
                               const QStringList& discovered) {
    ExternalLaunch result;
    const auto isFile = [](const QString& path) { return QFileInfo(path).isFile(); };
    const QProcessEnvironment system = QProcessEnvironment::systemEnvironment();
    const QProcessEnvironment environment = root.isEmpty() ? system : activatedEnvironment(system, root, isFile);
    QString program;
    if (parsed.kind == RunAnythingCommand::Kind::Interpreter) {
        program = resolveProjectPython(root, discovered);
        if (program.isEmpty()) {
            result.needsPython = true;
            return result;
        }
    } else {
        // 相對路徑（scripts/build.bat）以執行資料夾為準 / A relative path (scripts/build.bat) is taken from the run folder.
        const bool relativePath = !QDir::isAbsolutePath(parsed.program)
                                  && (parsed.program.contains(u'/') || parsed.program.contains(u'\\'));
        const QString typed = relativePath ? QDir(folder).filePath(parsed.program) : parsed.program;
        const QStringList paths = environment.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
        program = resolveCommandProgram(typed, root.isEmpty() ? QStringList{} : virtualEnvBinDirs(root), paths,
                                        pathExtensions(), isFile);
        if (program.isEmpty()) {
            result.missingProgram = parsed.program;
            return result;
        }
    }
    const LaunchPlan plan = planLaunch(program, parsed.arguments, isFile);
    if (!plan.error.isEmpty()) {
        result.error = plan.error;
        return result;
    }
    result.command = {plan.program, plan.arguments, folder, environment, plan.nativeArguments};
    return result;
}

QStringList readNpmScripts(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxPackageJsonBytes) {
        return {};
    }
    return npmScriptNames(file.readAll());
}

}  // namespace

void MainWindow::addRunAnythingActions(QMenu* runMenu) {
    // PyCharm 沒有給 Run Anything 快捷鍵，只有連按兩下 Ctrl / PyCharm binds Run Anything to double Ctrl only.
    addAction(runMenu, tr("Run Anything…\tDouble Ctrl"), QKeySequence(), [this] { runAnything(); });
    auto* filter = new DoubleTapFilter(this, DoubleTapFilter::Modifier::Control);
    connect(filter, &DoubleTapFilter::triggered, this, &MainWindow::runAnything);
}

QString MainWindow::runAnythingFolder() const {
    if (!projectRoot_.isEmpty()) {
        return projectRoot_;
    }
    const CodeEditor* editor = currentEditor();
    if (editor != nullptr && !editor->filePath().isEmpty()) {
        return QFileInfo(editor->filePath()).absolutePath();
    }
    return QDir::homePath();
}

void MainWindow::runAnything() {
    RunAnythingInputs inputs;
    for (const RunConfig& config : std::as_const(runConfigs_)) {
        inputs.configurations.append({config.name, runKindName(config.kind)});
    }
    if (!projectRoot_.isEmpty()) {
        inputs.recents = openSettings()->value(projectKey(projectRoot_, QLatin1StringView(kRecentKey))).toStringList();
    }
    if (fileIndex_ != nullptr && fileIndex_->isReady()) {
        for (const QString& path : fileIndex_->files()) {
            if (path.endsWith(QStringLiteral(".py"), Qt::CaseInsensitive)) {
                inputs.pythonFiles.append(path);
            }
        }
    }
    auto* popup = new RunAnythingPopup(this, std::move(inputs), runAnythingFolder());
    connect(popup, &RunAnythingPopup::executeRequested, this,
            [this](const QString& text, bool configuration, bool debug) { executeRunAnything(text, configuration, debug); });
    if (!projectRoot_.isEmpty()) {
        // package.json 在背景讀，讀完再補上 npm run 的建議 / package.json is read in the background, then npm run suggestions appear.
        auto* watcher = new QFutureWatcher<QStringList>(popup);
        connect(watcher, &QFutureWatcherBase::finished, popup, [popup, watcher] { popup->setNpmScripts(watcher->result()); });
        watcher->setFuture(QtConcurrent::run(runAnythingPool(), readNpmScripts,
                                             QDir(projectRoot_).filePath(QLatin1StringView(kPackageJson))));
    }
    popup->popup();
}

void MainWindow::executeRunAnything(const QString& text, bool configuration, bool debug) {
    if (configuration) {
        for (const RunConfig& config : std::as_const(runConfigs_)) {
            if (config.name == text) {
                debug ? debugConfig(config) : runConfig(config);
                return;
            }
        }
        return;
    }
    const RunAnythingCommand parsed = parseRunAnything(text);
    if (parsed.kind == RunAnythingCommand::Kind::Invalid) {
        return;
    }
    if (!projectRoot_.isEmpty()) {
        const std::unique_ptr<QSettings> settings = openSettings();
        const QString key = projectKey(projectRoot_, QLatin1StringView(kRecentKey));
        settings->setValue(key, pushRunAnythingRecent(settings->value(key).toStringList(), text));
    }
    if (parsed.kind != RunAnythingCommand::Kind::Python) {
        // 只有 Python 腳本、模組與 pytest 能除錯，其他指令一律照常執行。
        // Only Python scripts, modules and pytest can be debugged; anything else simply runs.
        launchExternalCommand(text);
        return;
    }
    RunConfig config = parsed.config;
    if (projectRoot_.isEmpty()) {
        // 沒有專案時，相對路徑以目前檔案的資料夾為準 / Without a project, relative paths start at the current file's folder.
        const QString folder = runAnythingFolder();
        config.workingDirectory = folder;
        if (config.kind == RunConfig::Kind::Script && QFileInfo(config.target).isRelative()) {
            config.target = QDir(folder).filePath(config.target);
        }
    }
    debug ? debugConfig(config) : runConfig(config);
}

void MainWindow::launchExternalCommand(const QString& text) {
    if (!saveAll([this, text] { launchExternalCommand(text); })) {
        return;
    }
    const RunAnythingCommand parsed = parseRunAnything(text);
    const QString root = projectRoot_;
    const QString folder = runAnythingFolder();
    const QStringList discovered = PythonDiscovery::instance().interpreters();
    auto* watcher = new QFutureWatcher<ExternalLaunch>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, root, text] {
        watcher->deleteLater();
        // 換了專案就不再啟動舊專案的指令 / A project switch drops the old project's command.
        if (root != projectRoot_) {
            return;
        }
        const ExternalLaunch result = watcher->result();
        if (result.needsPython) {
            offerPythonSetup(tr("Run"));
        } else if (!result.missingProgram.isEmpty()) {
            statusBar()->showMessage(tr("Cannot find %1 on PATH").arg(result.missingProgram), kStatusMessageMs);
        } else if (!result.error.isEmpty()) {
            statusBar()->showMessage(result.error, kStatusMessageMs);
            appendLog(result.error);
        } else {
            showBottomPanel(run_);
            RunOptions options;
            options.displayCommand = text;
            run_->run(text, result.command, std::move(options));
        }
    });
    watcher->setFuture(QtConcurrent::run(runAnythingPool(), [parsed, folder, root, discovered] {
        return prepareExternal(parsed, folder, root, discovered);
    }));
}

}  // namespace je
