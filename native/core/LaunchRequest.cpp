#include "core/LaunchRequest.h"

#include "core/LspTypes.h"
#include "core/ProcessList.h"
#include "core/ProjectRoot.h"

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThread>
#include <QUuid>

#include <algorithm>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace je {

namespace {

constexpr int kHashLength = 16;
constexpr int kPollMs = 5;
// 某些檔案系統的修改時間只精確到兩秒 / Some file systems record modification times in two-second steps.
constexpr int kFileTimeSlackSeconds = 2;
constexpr qint64 kMaxFileBytes = 64 * 1024;
constexpr char kLockName[] = "/window.lock";
constexpr char kProjectName[] = "/project";

QString folderFor(const QString& parentFolder, const QString& projectRoot) {
    const QByteArray digest = QCryptographicHash::hash(pathKey(projectRoot).toUtf8(), QCryptographicHash::Sha256);
    return QDir(parentFolder).filePath(QString::fromLatin1(digest.toHex().left(kHashLength)));
}

QByteArray readSmallFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.size() <= kMaxFileBytes ? file.readAll() : QByteArray();
}

bool writeFile(const QString& path, const QByteArray& content) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.commit();
}

/// path 在 root 底下的另一個 worktree 裡：那是另一份程式碼，不能交給開著 root 的視窗
/// path is in another worktree below root. That is a different copy of the code, so the window with root open must not take it.
bool isInOtherWorktree(const QString& path, const QString& root) {
    const QString rootKey = pathKey(root);
    for (QString folder = path; pathKey(folder) != rootKey; folder = QFileInfo(folder).absolutePath()) {
        const QString link = folder + QStringLiteral("/.git");
        if (QFileInfo(link).isFile() && readSmallFile(link).contains("/worktrees/")) {
            return true;
        }
        if (QDir(folder).isRoot()) {
            break;
        }
    }
    return false;
}

struct Owner {
    QString folder;
    QString root;
    qint64 process = 0;
};

/// 開著這個路徑的視窗；有好幾個時選最靠近的專案 / The window that has this path open; the innermost project of several.
std::optional<Owner> findOwner(const QString& parentFolder, const QString& path) {
    std::optional<Owner> best;
    for (const QFileInfo& entry : QDir(parentFolder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString folder = entry.absoluteFilePath();
        const QString root = QString::fromUtf8(readSmallFile(folder + QLatin1StringView(kProjectName)));
        if ((best && root.size() <= best->root.size()) || !belongsToProject(path, root)) {
            continue;
        }
        QLockFile lock(folder + QLatin1StringView(kLockName));
        lock.setStaleLockTime(0);
        // 拿得到鎖表示那個視窗已經不在 / Getting the lock means that window is gone.
        if (lock.tryLock(0)) {
            continue;
        }
        Owner owner{folder, root, 0};
        QString host;
        QString application;
        if (lock.getLockInfo(&owner.process, &host, &application)) {
            best = owner;
        }
    }
    return best;
}

}  // namespace

bool isWithin(const QString& path, const QString& root) {
    const QString key = pathKey(path);
    const QString rootKey = pathKey(root);
    return !rootKey.isEmpty() && (key == rootKey || key.startsWith(rootKey.endsWith(u'/') ? rootKey : rootKey + u'/'));
}

bool belongsToProject(const QString& path, const QString& root) {
    return isWithin(path, root) && !isInOtherWorktree(path, root);
}

LaunchRequest parseLaunchArguments(const QStringList& arguments, const QString& currentFolder) {
    LaunchRequest request;
    QString target;
    for (const QString& argument : arguments) {
        if (argument == QStringLiteral("--review")) {
            request.review = true;
        } else if (argument == QStringLiteral("--background")) {
            request.background = true;
        } else if (target.isEmpty()) {
            target = argument;
        }
    }
    if (target.isEmpty()) {
        if (request.review || request.background) {
            request.path = findProjectRoot(QDir::cleanPath(currentFolder));
        }
        return request;
    }
    const QDir folder(currentFolder);
    const auto absolute = [&folder](const QString& path) { return QDir::cleanPath(folder.absoluteFilePath(QDir::fromNativeSeparators(path))); };
    static const QRegularExpression withLine(QStringLiteral("^(.+?):(\\d+)(?::\\d+)?$"));
    const QRegularExpressionMatch match = withLine.match(target);
    if (!QFileInfo::exists(absolute(target)) && match.hasMatch() && QFileInfo(absolute(match.captured(1))).isFile()) {
        request.path = absolute(match.captured(1));
        request.line = match.captured(2).toInt();
        return request;
    }
    // 不存在的路徑當作沒有指定 / A path that does not exist counts as none.
    if (QFileInfo::exists(absolute(target))) {
        request.path = absolute(target);
    }
    return request;
}

QByteArray serializeLaunchRequest(const LaunchRequest& request) {
    return QJsonDocument(QJsonObject{{"path", request.path}, {"line", request.line}, {"review", request.review}, {"background", request.background},
                                     {"mcp", request.mcpPipe}, {"terminal", request.terminal}, {"turn", request.turn}})
        .toJson(QJsonDocument::Compact);
}

std::optional<LaunchRequest> readLaunchRequest(const QByteArray& json) {
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    const QString path = object.value("path").toString();
    if (path.isEmpty() || !QDir::isAbsolutePath(path)) {
        return std::nullopt;
    }
    LaunchRequest request{QDir::cleanPath(path), std::max(0, object.value("line").toInt()), object.value("review").toBool()};
    request.background = object.value("background").toBool();
    request.mcpPipe = object.value("mcp").toString();
    request.terminal = object.value("terminal").toString();
    request.turn = object.value("turn").toString();
    return request.mcpPipe.isEmpty() || isMcpPipeName(request.mcpPipe) ? std::optional(request) : std::nullopt;
}

bool isMcpPipeName(const QString& name) {
    static const QRegularExpression pattern(QStringLiteral("^jeditor-mcp-[0-9a-f]{32}$"));
    return pattern.match(name).hasMatch();
}

QString newMcpPipeName() {
    return QStringLiteral("jeditor-mcp-") + QUuid::createUuid().toString(QUuid::Id128);
}

ProjectInstance::ProjectInstance(QString parentFolder, QFileSystemWatcher* watcher, QObject* parent)
    : QObject(parent), parentFolder_(std::move(parentFolder)), watcher_(watcher) {
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString& folder) {
        if (isClaimed() && pathKey(folder) == pathKey(folder_)) {
            readRequests();
        }
    });
}

ProjectInstance::~ProjectInstance() {
    release();
}

void ProjectInstance::release() {
    if (lock_ == nullptr) {
        return;
    }
    if (watcher_ != nullptr) {
        watcher_->removePath(folder_);
    }
    QFile::remove(folder_ + QLatin1StringView(kProjectName));
    lock_.reset();
    QDir().rmdir(folder_);
}

void ProjectInstance::claim(const QString& projectRoot) {
    if (isClaimed() && pathKey(projectRoot) == pathKey(root_)) {
        return;
    }
    release();
    if (projectRoot.isEmpty()) {
        return;
    }
    root_ = projectRoot;
    folder_ = folderFor(parentFolder_, projectRoot);
    if (!QDir().mkpath(folder_)) {
        return;
    }
    auto lock = std::make_unique<QLockFile>(folder_ + QLatin1StringView(kLockName));
    lock->setStaleLockTime(0);
    if (!lock->tryLock(0)) {
        return;
    }
    // 上一個視窗沒處理完的要求已經過期 / Requests the previous window never read are out of date.
    for (const QString& name : QDir(folder_).entryList({QStringLiteral("*.json")}, QDir::Files)) {
        QFile::remove(folder_ + u'/' + name);
    }
    lock_ = std::move(lock);
    watcher_->addPath(folder_);
    writeFile(folder_ + QLatin1StringView(kProjectName), projectRoot.toUtf8());
}

void ProjectInstance::readRequests() {
    for (const QString& name : QDir(folder_).entryList({QStringLiteral("*.json")}, QDir::Files)) {
        const QString path = folder_ + u'/' + name;
        const std::optional<LaunchRequest> request = readLaunchRequest(readSmallFile(path));
        // 刪掉檔案就是告訴對方「我接手了」/ Removing the file tells the other side that it was taken.
        if (QFile::remove(path) && request && isWithin(request->path, root_)) {
            emit requested(*request);
        }
    }
}

QStringList ProjectInstance::openProjects(const QString& parentFolder) {
    QStringList roots;
    for (const QFileInfo& entry : QDir(parentFolder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        const QString folder = entry.absoluteFilePath();
        const QString root = QString::fromUtf8(readSmallFile(folder + QLatin1StringView(kProjectName)));
        if (root.isEmpty() || pathKey(folder) != pathKey(folderFor(parentFolder, root))) {
            continue;
        }
        const QString path = folder + QLatin1StringView(kLockName);
        QLockFile lock(path);
        qint64 pid = 0;
        QString host;
        QString app;
        if (!lock.getLockInfo(&pid, &host, &app) || pid <= 0) {
            continue;
        }
        // 異常結束後可能留下舊鎖，程序編號也可能已被別人使用。
        // A crash can leave a lock behind and the process number may have been reused.
        const auto started = processUse(pid).started;
        if (started.isValid() && started <= QFileInfo(path).lastModified().addSecs(kFileTimeSlackSeconds)) {
            roots.append(root);
        }
    }
    return roots;
}

bool ProjectInstance::handOver(const QString& parentFolder, const LaunchRequest& request, int timeoutMs) {
    if (request.path.isEmpty()) {
        return false;
    }
    const std::optional<Owner> owner = findOwner(parentFolder, request.path);
    if (!owner) {
        return false;
    }
#ifdef Q_OS_WIN
    // 使用者剛啟動的是這個程式，只有它能把「到前面」的權利讓給已開著的視窗
    // The user started this process, so only it can pass on the right to come to the front.
    AllowSetForegroundWindow(static_cast<DWORD>(owner->process));
#endif
    const QString path = owner->folder + u'/' + QUuid::createUuid().toString(QUuid::Id128) + QStringLiteral(".json");
    if (!writeFile(path, serializeLaunchRequest(request))) {
        return false;
    }
    QElapsedTimer timer;
    timer.start();
    while (QFileInfo::exists(path)) {
        if (timer.hasExpired(timeoutMs)) {
            // 收不回來表示對方剛好拿走了 / Not being able to take it back means the other side just took it.
            return !QFile::remove(path);
        }
        QThread::msleep(kPollMs);
    }
    return true;
}

}  // namespace je
