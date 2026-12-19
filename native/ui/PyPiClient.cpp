#include "ui/PyPiClient.h"

#include "core/ProcessCleanup.h"
#include "core/RemoteJobs.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProcess>
#include <QProcessEnvironment>
#include <QtConcurrentRun>

#include <memory>
#include <utility>

namespace je {

namespace {

// 同時查詢的 curl 數：檢查上百個套件的更新時也不會一次開上百支程序
// The curl processes run at once, so checking hundreds of packages never starts hundreds of processes.
constexpr int kMaxConcurrent = 4;
// curl --fail 遇到 HTTP 錯誤時的結束碼 / curl --fail's exit code for an HTTP error.
constexpr int kCurlHttpError = 22;
constexpr int kMaxErrorChars = 300;

struct SessionCache {
    QHash<QString, PyPiProject> found;
    QSet<QString> missing;
};

SessionCache& sessionCache() {
    // 只在介面執行緒使用 / Used on the UI thread only.
    static SessionCache cache;
    return cache;
}

QString findCurl(const QString& projectRoot) {
    const QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
#ifdef Q_OS_WIN
    // 優先用 Windows 自帶的 curl，不用 PATH 上可能被換掉的那一個 / Prefer Windows' own curl over one found on PATH.
    const QString system = QDir(environment.value(QStringLiteral("SystemRoot"), QStringLiteral("C:/Windows")))
                               .filePath(QStringLiteral("System32/curl.exe"));
    if (QFileInfo(system).isFile()) {
        return system;
    }
#endif
    return trustedClient(QStringLiteral("curl"), environment, projectRoot);
}

}  // namespace

PyPiClient::PyPiClient(const QString& projectRoot, QStringList curlCommand, QObject* parent)
    : QObject(parent), projectRoot_(projectRoot), curl_(std::move(curlCommand)), curlResolved_(!curl_.isEmpty()) {}

PyPiClient::~PyPiClient() {
    for (QProcess* process : std::as_const(processes_)) {
        retireProcess(process, this);
    }
}

void PyPiClient::clearSessionCache() {
    sessionCache() = {};
}

std::optional<PyPiProject> PyPiClient::project(const QString& name) const {
    const auto it = sessionCache().found.constFind(normalizedPackageName(name));
    return it != sessionCache().found.cend() ? std::optional<PyPiProject>(*it) : std::nullopt;
}

bool PyPiClient::isMissing(const QString& name) const {
    return sessionCache().missing.contains(normalizedPackageName(name));
}

bool PyPiClient::isPending(const QString& name) const {
    const QString key = normalizedPackageName(name);
    return inFlight_.contains(key) || queue_.contains(key);
}

void PyPiClient::request(const QString& name, Priority priority) {
    const QString key = normalizedPackageName(name);
    if (!isValidPackageName(name) || sessionCache().found.contains(key) || sessionCache().missing.contains(key)
        || inFlight_.contains(key)) {
        return;
    }
    if (priority == Priority::Interactive) {
        queue_.removeAll(key);
        queue_.prepend(key);
    } else if (!queue_.contains(key)) {
        queue_.append(key);
    }
    startNext();
}

void PyPiClient::cancelBackground() {
    queue_.clear();
}

void PyPiClient::resolveCurl() {
    if (resolving_) {
        return;
    }
    // 找 curl 要讀 PATH 上的資料夾，放到工作執行緒 / Finding curl reads the PATH folders, so it runs on a worker.
    resolving_ = true;
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher] {
        watcher->deleteLater();
        resolving_ = false;
        curlResolved_ = true;
        const QString curl = watcher->result();
        if (!curl.isEmpty()) {
            curl_ = QStringList{curl};
        }
        startNext();
    });
    watcher->setFuture(QtConcurrent::run(&findCurl, projectRoot_));
}

void PyPiClient::startNext() {
    if (!curlResolved_) {
        resolveCurl();
        return;
    }
    if (curl_.isEmpty()) {
        for (const QString& key : std::exchange(queue_, {})) {
            emit failed(key, tr("curl was not found, so PyPI cannot be searched."));
        }
        return;
    }
    while (processes_.size() < kMaxConcurrent && !queue_.isEmpty()) {
        launch(queue_.takeFirst());
    }
}

void PyPiClient::launch(const QString& key) {
    auto* process = new QProcess(this);
    inFlight_.insert(key);
    processes_.insert(key, process);
    const auto body = std::make_shared<QByteArray>();
    connect(process, &QProcess::readyReadStandardOutput, this, [process, body] {
        body->append(process->readAllStandardOutput());
        // 回應超過上限就停，不把整份讀進記憶體 / Stop once the answer passes the cap instead of reading it all.
        if (body->size() > pypiMaxResponseBytes()) {
            process->kill();
        }
    });
    connect(process, &QProcess::finished, this, [this, key, process, body](int exitCode, QProcess::ExitStatus status) {
        body->append(process->readAllStandardOutput());
        const bool complete = status == QProcess::NormalExit && body->size() <= pypiMaxResponseBytes();
        finishProcess(key, process, complete ? exitCode : -1);
        if (complete && exitCode == 0) {
            parse(key, *body);
        }
        startNext();
    });
    connect(process, &QProcess::errorOccurred, this, [this, key, process](QProcess::ProcessError error) {
        // 啟動失敗不會有 finished，要在這裡收尾 / A failed start never emits finished, so clean up here.
        if (error == QProcess::FailedToStart && processes_.value(key) == process) {
            finishProcess(key, process, -1);
            startNext();
        }
    });
    process->start(curl_.first(), curl_.mid(1) + pypiCurlArguments(key));
}

void PyPiClient::finishProcess(const QString& key, QProcess* process, int exitCode) {
    processes_.remove(key);
    process->deleteLater();
    if (exitCode == 0) {
        return;
    }
    inFlight_.remove(key);
    const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed().left(kMaxErrorChars);
    // 只有 404 算「查無此專案」並記住；其他錯誤（離線、逾時、5xx）下次再試
    // Only a 404 means "no such project" and is remembered; other failures (offline, timeout, 5xx) retry later.
    if (exitCode == kCurlHttpError && error.contains(QLatin1String("404"))) {
        sessionCache().missing.insert(key);
        emit fetched(key);
        return;
    }
    emit failed(key, error.isEmpty() ? tr("The PyPI lookup failed.") : error);
}

void PyPiClient::parse(const QString& key, const QByteArray& body) {
    using Result = std::optional<PyPiProject>;
    auto* watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcher<Result>::finished, this, [this, key, watcher] {
        watcher->deleteLater();
        inFlight_.remove(key);
        const Result parsed = watcher->result();
        if (!parsed) {
            emit failed(key, tr("PyPI sent an answer that could not be read."));
            return;
        }
        sessionCache().found.insert(key, *parsed);
        emit fetched(key);
    });
    watcher->setFuture(QtConcurrent::run([body] { return parsePyPiProject(body); }));
}

}  // namespace je
