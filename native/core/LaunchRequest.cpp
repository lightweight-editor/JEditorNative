#include "core/LaunchRequest.h"

#include "core/LspTypes.h"
#include "core/ProcessList.h"
#include "core/ProjectRoot.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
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
#include <QTimer>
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
constexpr char kReceiverName[] = "/receiver";
constexpr char kReceiptSuffix[] = ".taken";
constexpr int kRetryReadMs = 50;
constexpr int kReceiptLifetimeMs = ProjectInstance::kHandOverMs + kFileTimeSlackSeconds * 1000;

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

// 舊視窗只會移除要求。新版把每次登記的識別碼帶進檔名，確認是原本的視窗讀取。
// Older windows only remove the request. A new window publishes a unique prefix for this registration.
std::optional<QString> requestPrefix(const Owner& owner) {
    const auto path = owner.folder + QLatin1StringView(kReceiverName);
    const auto token = readSmallFile(path);
    if (token.isEmpty() && !QFileInfo::exists(path)) {
        return QString();
    }
    const auto pid = QByteArray::number(owner.process) + '\n';
    if (!token.startsWith(pid)) {
        return std::nullopt;
    }
    const auto id = QString::fromLatin1(token.sliced(pid.size()));
    static const QRegularExpression identifier(QRegularExpression::anchoredPattern(QStringLiteral("[0-9a-f]{32}")));
    if (!identifier.match(id).hasMatch()) {
        return std::nullopt;
    }
    return id + u'-';
}

bool waitForRecipient(const QString& path, bool expectsReceipt, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (QFileInfo::exists(path)) {
        if (timer.hasExpired(timeoutMs)) {
            // 收回要求與接收端改名只有一方能成功 / Only the sender's withdrawal or the receiver's rename can win.
            if (QFile::remove(path)) {
                return false;
            }
            break;
        }
        QThread::msleep(kPollMs);
    }
    if (!expectsReceipt) {
        return !QFileInfo::exists(path);
    }
    const auto receipt = path + QLatin1StringView(kReceiptSuffix);
    return QFile::remove(receipt) || QFileInfo::exists(receipt);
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
    QFile::remove(folder_ + QLatin1StringView(kReceiverName));
    prefix_.clear();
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
    // 換視窗時淘汰舊要求，讓送出端有時間取走前一個視窗的回條。
    // Drop unread requests but leave time for senders to collect the previous window's receipts.
    const auto files = QDir(folder_).entryInfoList({"*.json", "*.json.taken"}, QDir::Files);
    const auto expireBefore = QDateTime::currentDateTimeUtc().addMSecs(-kReceiptLifetimeMs);
    for (const auto& file : files) {
        if (file.suffix() == "json" || file.lastModified() < expireBefore) {
            QFile::remove(file.absoluteFilePath());
        }
    }
    lock_ = std::move(lock);
    const auto id = QUuid::createUuid().toString(QUuid::Id128);
    prefix_ = id + u'-';
    const auto token = QByteArray::number(QCoreApplication::applicationPid()) + '\n' + id.toLatin1();
    if (!watcher_ || !watcher_->addPath(folder_) || !writeFile(folder_ + QLatin1StringView(kReceiverName), token)
        || !writeFile(folder_ + QLatin1StringView(kProjectName), projectRoot.toUtf8())) {
        release();
    }
}

void ProjectInstance::readRequests(bool retry) {
    const auto current = prefix_;
    bool unreadable = false;
    for (const QString& name : QDir(folder_).entryList({QStringLiteral("*.json")}, QDir::Files)) {
        const bool expectsReceipt = name.contains(u'-');
        if (expectsReceipt && !name.startsWith(current)) {
            continue;
        }
        const QString path = folder_ + u'/' + name;
        const auto data = readSmallFile(path);
        const auto request = readLaunchRequest(data);
        if (!request || !isWithin(request->path, root_)) {
            unreadable |= data.isEmpty() && QFileInfo::exists(path);
            continue;
        }
        if (expectsReceipt ? QFile::rename(path, path + QLatin1StringView(kReceiptSuffix)) : QFile::remove(path)) {
            emit requested(*request);
            if (current != prefix_) {
                return;
            }
        } else {
            unreadable |= QFileInfo::exists(path);
        }
    }
    if (retry && unreadable) {
        // Windows 可能在檔案可讀之前發出通知。僅為這次登記再試一次。
        // Windows can notify before a file is readable. Retry once, only for this registration.
        QTimer::singleShot(kRetryReadMs, this, [this, current] {
            if (prefix_ == current) {
                readRequests(false);
            }
        });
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
    const auto data = serializeLaunchRequest(request);
    if (data.size() > kMaxFileBytes || !readLaunchRequest(data)) {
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
    const auto prefix = requestPrefix(*owner);
    if (!prefix) {
        return false;
    }
    const auto path = owner->folder + u'/' + *prefix + QUuid::createUuid().toString(QUuid::Id128) + QStringLiteral(".json");
    return writeFile(path, data) && waitForRecipient(path, !prefix->isEmpty(), timeoutMs);
}

}  // namespace je
