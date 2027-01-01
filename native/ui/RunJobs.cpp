#include "ui/RunJobs.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/Interpreter.h"
#include "core/RemoteRun.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"
#include "ui/DebugSession.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProcess>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {
namespace {

// 永不解構，QApplication 結束時清空並短暫等待（見 core/WorkerPools）
// Never destroyed; drained briefly when QApplication ends (see core/WorkerPools).
QThreadPool* preparationPool() {
    static QThreadPool* const pool = createWorkerPool(2);
    return pool;
}

template<class Result, class Job>
QObject* startJob(QObject* owner, FileIndex* index, const QString& title, Job work, std::function<void(Result)> ready) {
    auto* watcher = new QFutureWatcher<Result>(owner);
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    const auto stop = [cancel] { cancel->store(true); };
    QObject::connect(watcher, &QObject::destroyed, stop);
    if (index) {
        // 即使快速切回相同路徑，先前的專案也不能啟動指令或改寫選單。
        // Never launch an old request after a round trip to another project with the same path.
        QObject::connect(index, &FileIndex::projectChanged, watcher, stop);
    }
    BackgroundTasks::instance().watch(watcher, title, stop);
    QObject::connect(watcher, &QFutureWatcherBase::finished, owner, [watcher, ready = std::move(ready), cancel] {
        watcher->deleteLater();
        if (!cancel->load()) {
            ready(watcher->future().takeResult());
        }
    });
    watcher->setFuture(QtConcurrent::run(preparationPool(), [work = std::move(work), cancel] {
        return cancel->load() ? Result{} : work(*cancel);
    }));
    return watcher;
}

// 遠端專案：指令仍用鏡像的路徑組，直譯器、環境變數與「有沒有 pytest」則以主機為準。
// A remote project: the command is still built with the mirror's paths, while the interpreter, the environment and
// whether pytest exists are the host's.
PreparedRun prepareRemote(const RunPreparation& input, const std::atomic_bool& cancel) {
    PreparedRun result;
    RunConfig config = input.config;
    const RemoteHost& host = *input.remote;
    config.target = QDir::fromNativeSeparators(config.target);
    if (config.kind == RunConfig::Kind::Shell) {
        if (!remoteProgramAllowed(config.interpreter)) {
            result.error = QObject::tr("Choose a shell on the remote host for this configuration, such as bash or /bin/sh.");
            return result;
        }
    } else if (!config.interpreter.startsWith(u'/') || !remoteProgramAllowed(config.interpreter)) {
        // 本機的直譯器路徑在主機上沒有意義 / A local interpreter path means nothing on the host.
        config.interpreter.clear();
    }
    if (config.kind == RunConfig::Kind::Tests) {
        config.kind = remoteHasPytest(host, cancel, &result.error) ? RunConfig::Kind::Pytest : RunConfig::Kind::Unittest;
        if (cancel || !result.error.isEmpty()) {
            return result;
        }
    }
    const bool server = config.kind == RunConfig::Kind::DjangoServer || config.kind == RunConfig::Kind::Flask
                        || config.kind == RunConfig::Kind::FastApi;
    if (server && host.kind == RemoteHost::Kind::Docker && config.host.trimmed().isEmpty()) {
        // 容器公開的埠接不到只聽容器內 127.0.0.1 的伺服器 / A published port does not reach a server that listens on the
        // container's own 127.0.0.1.
        config.host = QStringLiteral("0.0.0.0");
    }
    result.command = buildRunCommand(config, input.layout, host.python, QProcessEnvironment(), &result.error);
    result.command.remote = host;
    result.command.forwardedPort = server ? frameworkPort(config) : 0;
    return result;
}

PreparedRun prepare(const RunPreparation& input, const std::atomic_bool& cancel) {
    if (input.remote) {
        return prepareRemote(input, cancel);
    }
    PreparedRun result;
    auto environment = QProcessEnvironment::systemEnvironment();
    QString interpreter = input.config.interpreter;
    if (input.config.kind != RunConfig::Kind::Shell) {
        if (interpreter.isEmpty()) {
            interpreter = resolveProjectPython(input.layout.root(), input.discovered);
        }
        if (interpreter.isEmpty()) {
            result.needsPython = true;
            return result;
        }
        if (!cancel && input.setupPlots) {
            result.plotFolder = input.setupPlots(environment);
        }
    }
    if (!cancel) {
        result.command = buildRunCommand(input.config, input.layout, interpreter, environment, &result.error);
    }
    return result;
}

}  // namespace

QString resolveProjectPython(const QString& root, const QStringList& discovered) {
    const auto settings = openSettings();
    auto configured = settings->value(projectKey(root, QLatin1StringView(settings_keys::kProjectInterpreter))).toString();
    if (configured.isEmpty()) {
        configured = settings->value(settings_keys::kInterpreter).toString();
    }
    if (!configured.isEmpty()) {
        return configured;
    }
    auto found = findPythonInterpreter(root);
    return found.isEmpty() ? discovered.value(0) : found;
}

QObject* discoverRunConfigs(QObject* owner, FileIndex* index, const QString& root, std::function<void(RunImport)> ready) {
    return startJob(owner, index, QObject::tr("Reading run configurations…"),
             [root](const std::atomic_bool& cancel) { return importPyCharmRunConfigs(root, &cancel); }, std::move(ready));
}

QObject* detectFrameworks(QObject* owner, FileIndex* index, const QString& root, std::function<void(FrameworkScan)> ready) {
    return startJob(owner, index, QObject::tr("Looking for Django, Flask and FastAPI…"),
                    [root](const std::atomic_bool& cancel) { return detectWebFrameworks(root, &cancel); }, std::move(ready));
}

void prepareRun(QObject* owner, FileIndex* index, RunPreparation request, std::function<void(PreparedRun)> ready) {
    const auto title = QObject::tr("Preparing %1…").arg(request.config.name);
    startJob(owner, index, title,
             [request = std::move(request)](const std::atomic_bool& cancel) { return prepare(request, cancel); }, std::move(ready));
}

QString testReportPath(const ConsoleDirectory& directory) {
    return directory->filePath(QStringLiteral("results.xml"));
}

QFuture<PreparedTests> prepareTests(const QStringList& arguments, QStringList targets) {
    return createConsoleDirectory(QStringLiteral("tests")).then(
        QtFuture::Launch::Async, [arguments, targets = std::move(targets)](ConsoleDirectory dir) {
            TestInvocation invocation;
            if (dir->isValid()) {
                invocation = prepareTestInvocation(arguments, targets, testReportPath(dir));
            } else {
                invocation.error = dir->errorString();
            }
            return PreparedTests{std::move(dir), std::move(invocation)};
        });
}

RunConfig testConfig(const QString& target) {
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
    config.name = config.kind == RunConfig::Kind::Pytest ? QCoreApplication::translate("je::MainWindow", "pytest in %1").arg(QFileInfo(target).fileName())
                                                         : QCoreApplication::translate("je::MainWindow", "Tests in %1").arg(QFileInfo(target).fileName());
    config.target = target;
    return config;
}

DebugLaunch debugLaunch(const QString& root, const RunConfig& config, const RunCommand& command) {
    DebugLaunch launch;
    launch.python = command.program;
    launch.workingDirectory = command.workingDirectory;
    launch.environment = command.environment;
    launch.orderedCases = command.orderedCases;
    launch.targetCase = command.targetCase;
    launch.arguments = QProcess::splitCommand(config.parameters);
    if (config.kind == RunConfig::Kind::Module) {
        launch.module = config.target;
    } else if (config.kind != RunConfig::Kind::Script) {
        // 測試與工具沿用執行指令的模組及參數 / Debug tests and tools with the module and arguments used by Run.
        const QStringList arguments = command.arguments;
        // Django 從 manage.py 開始，參數裡的 -m 不是模組 / Django starts at manage.py; a -m among its arguments is no module.
        const bool django = config.kind == RunConfig::Kind::DjangoServer || config.kind == RunConfig::Kind::DjangoManage;
        const qsizetype module = django ? -1 : arguments.indexOf(QStringLiteral("-m"));
        if (module >= 0 && module + 1 < arguments.size()) {
            launch.module = arguments[module + 1];
            launch.arguments = arguments.mid(module + 2);
            if (!launch.orderedCases.isEmpty()) {
                launch.pythonArguments = arguments.first(module);
            }
        } else {
            const qsizetype runner = std::find_if(arguments.cbegin(), arguments.cend(),
                                                  [](const QString& a) { return a.endsWith(QStringLiteral(".py")); })
                                     - arguments.cbegin();
            launch.program = arguments.value(runner);
            launch.arguments = arguments.mid(runner + 1);
        }
    } else {
        launch.program = QFileInfo(config.target).isAbsolute() ? config.target : QDir(root).filePath(config.target);
    }
    if (command.remote) {
        launch.remote = command.remote;
        launch.remoteCommand = command;
        launch.remoteCommand->arguments = (launch.module.isEmpty() ? QStringList{launch.program}
                                                                   : QStringList{QStringLiteral("-m"), launch.module})
                                          + launch.arguments;
    }
    return launch;
}

}  // namespace je
