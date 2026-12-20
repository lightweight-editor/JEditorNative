#include "ui/RunJobs.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/Interpreter.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"

#include <QFutureWatcher>
#include <QThreadPool>
#include <QtConcurrentRun>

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

PreparedRun prepare(const RunPreparation& input, const std::atomic_bool& cancel) {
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

}  // namespace je
