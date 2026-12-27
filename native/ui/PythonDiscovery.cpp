#include "ui/PythonDiscovery.h"

#include "core/ClientProcess.h"
#include "core/Packages.h"
#include "core/WorkerPools.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr ClientLimits kDiscoveryLimits{1024 * 1024, 6000};
constexpr int kListingTools = 2;

QStringList installedPaths(const QByteArray& data) {
    QStringList result;
    for (const auto& python : parseUvInstalled(data)) result.append(python.path);
    return result;
}

QStringList launcherPaths(const QByteArray& data) {
    return parsePyLauncherList(QString::fromLocal8Bit(data));
}

QString normalised(const QString& path) {
    return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

QString firstExisting(const QStringList& candidates) {
    for (const QString& candidate : candidates) {
        if (QFileInfo(candidate).isFile()) {
            return candidate;
        }
    }
    return {};
}

}  // namespace

PythonDiscovery::PythonDiscovery(QObject* parent) : QObject(parent) {
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        refreshQueued_ = false;
        if (cancelled_) cancelled_->store(true);
    });
}

PythonDiscovery& PythonDiscovery::instance() {
    static PythonDiscovery* discovery = new PythonDiscovery(QCoreApplication::instance());
    return *discovery;
}

InstallTools PythonDiscovery::tools() const {
    const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    InstallTools tools;
    tools.uv = firstExisting(uvCandidates(environment, QString()));
#ifdef Q_OS_WIN
    tools.winget = QStandardPaths::findExecutable(QStringLiteral("winget"));
    // 只用 Windows 自帶的 curl，不用 PATH 上可能被換掉的那一個 / Only Windows' own curl, never one found on PATH.
    const QString systemCurl = QDir(environment.value(QStringLiteral("SystemRoot"), QStringLiteral("C:/Windows")))
                                   .filePath(QStringLiteral("System32/curl.exe"));
    tools.curl = QFileInfo(systemCurl).isFile() ? normalised(systemCurl) : QString();
#endif
    return tools;
}

void PythonDiscovery::addFound(const QString& python) {
    if (python.isEmpty() || !QFileInfo(python).isFile()) {
        return;
    }
    const QString path = normalised(python);
    if (!interpreters_.contains(path, Qt::CaseInsensitive)) {
        interpreters_.append(path);
    }
}

void PythonDiscovery::ensureScanned() {
    if (!scanned_ && pending_ == 0) {
        refresh();
    }
}

void PythonDiscovery::refresh() {
    if (pending_ > 0) {
        // 安裝完成時舊搜尋可能還沒結束。只保留一次重查，不發布過時的路徑。
        // An installation may finish during discovery. Coalesce refreshes and suppress stale results.
        refreshQueued_ = true;
        cancelled_->store(true);
        return;
    }
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    interpreters_.clear();
    // 快的部分同步做：PATH 與 python.org 的使用者安裝資料夾 / The quick part is synchronous: PATH and the python.org folders.
    addFound(QStandardPaths::findExecutable(QStringLiteral("python")));
    addFound(QStandardPaths::findExecutable(QStringLiteral("python3")));
    const QString localAppData = QProcessEnvironment::systemEnvironment().value(QStringLiteral("LOCALAPPDATA"));
    if (!localAppData.isEmpty()) {
        for (const QString& python : pythonOrgInstalls(QDir(localAppData).filePath(QStringLiteral("Programs/Python")))) {
            addFound(python);
        }
    }
    if (const QString uv = tools().uv; !uv.isEmpty()) {
        startProbe(uvInstalledListCommand(uv), installedPaths);
    }
    if (const QString launcher = QStandardPaths::findExecutable(QStringLiteral("py")); !launcher.isEmpty()) {
        startProbe({launcher, QStringLiteral("-0p")}, launcherPaths);
    }
    if (pending_ == 0) {
        scanned_ = true;
        emit updated();
    }
}

void PythonDiscovery::startProbe(const QStringList& command, QStringList (*parse)(const QByteArray&)) {
    // 兩個工具可一起查詢，且不能讓其中一個卡住歡迎頁或換專案後的測試設定。
    // Run both listings concurrently. Neither can hold up the welcome page or a new project's test setup.
    static auto* pool = createWorkerPool(kListingTools);
    const RunCommand request{command.first(), command.mid(1), QDir::currentPath(), QProcessEnvironment::systemEnvironment()};
    ++pending_;
    auto* watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        if (!cancelled_->load()) {
            for (const auto& path : watcher->result()) {
                if (!interpreters_.contains(path, Qt::CaseInsensitive)) interpreters_.append(path);
            }
        }
        probeFinished();
    });
    watcher->setFuture(QtConcurrent::run(pool, [request, parse, flag = cancelled_] {
        QStringList result;
        if (flag->load()) return result;
        const auto reply = runClient(request, {}, kDiscoveryLimits, [flag] { return flag->load(); });
        if (reply.end != ClientReply::End::Exited || reply.code != 0) return result;
        for (const auto& path : parse(reply.output)) {
            if (flag->load()) break;
            if (QFileInfo(path).isFile()) result.append(normalised(path));
        }
        return result;
    }));
}

void PythonDiscovery::probeFinished() {
    if (--pending_ != 0) return;
    if (refreshQueued_) {
        refreshQueued_ = false;
        return refresh();
    }
    if (cancelled_->load()) return;
    scanned_ = true;
    emit updated();
}

}  // namespace je
