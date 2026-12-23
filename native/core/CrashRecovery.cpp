#include "core/CrashRecovery.h"

#include "core/WorkerPools.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QThreadPool>
#include <QUuid>

#include <algorithm>
#include <atomic>
#include <utility>

namespace je {

namespace {

constexpr char kLockName[] = "session.lock";
constexpr char kPendingName[] = "pending";
constexpr char kBackupPattern[] = "*.json";
constexpr qint64 kMaxBackupBytes = 32LL * 1024 * 1024;
constexpr int kMaxPending = 200;

QThreadPool* recoveryPool() {
    static QThreadPool* pool = createWorkerPool(1);
    return pool;
}

QString backupName(const QString& path) {
    return QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex().left(32))
           + QStringLiteral(".json");
}

QString diskState(const QString& path) {
    const QFileInfo info(path);
    return info.isFile() ? QStringLiteral("%1-%2").arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch()) : QString();
}

std::optional<RecoveredDocument> readBackup(const QString& file) {
    QFile source(file);
    if (source.size() > kMaxBackupBytes || !source.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const QJsonObject object = QJsonDocument::fromJson(source.readAll()).object();
    RecoveredDocument document{file, object.value("path").toString(), object.value("text").toString(),
                               QDateTime::fromString(object.value("time").toString(), Qt::ISODateWithMs), false};
    if (document.path.isEmpty() || !QDir::isAbsolutePath(document.path) || !object.value("text").isString()) {
        return std::nullopt;
    }
    document.changedOnDisk = diskState(document.path) != object.value("disk").toString();
    return document;
}

// 同一個檔案留下兩份時保留較新的 / When a file left two backups, the newer one stays.
void movePending(const QString& file, const QString& pending) {
    const QString target = pending + u'/' + QFileInfo(file).fileName();
    if (QFile::exists(target)) {
        const auto existing = readBackup(target);
        const auto incoming = readBackup(file);
        if (!incoming || (existing && existing->time >= incoming->time)) {
            return;
        }
        QFile::remove(target);
    }
    QFile::rename(file, target);
}

// 鎖得住就表示那個程式已經不在；還在執行的工作階段會鎖著自己的資料夾
// A lock we can take means that program is gone; a running session keeps its own folder locked.
void adoptSession(const QString& folder, const QString& pending) {
    QLockFile lock(folder + u'/' + QLatin1StringView(kLockName));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        return;
    }
    const auto files = QDir(folder).entryInfoList({QLatin1StringView(kBackupPattern)}, QDir::Files | QDir::NoSymLinks);
    for (const QFileInfo& file : files) {
        movePending(file.filePath(), pending);
    }
    lock.unlock();
    QDir(folder).removeRecursively();
}

}  // namespace

struct RecoverySession::Folder {
    explicit Folder(QString root) : base(std::move(root)) {}

    // 只在工作執行緒呼叫 / Called on the worker only.
    bool prepare() {
        if (lock) {
            return true;
        }
        path = base + u'/' + QUuid::createUuid().toString(QUuid::Id128);
        if (!QDir().mkpath(path)) {
            return false;
        }
        auto created = std::make_unique<QLockFile>(path + u'/' + QLatin1StringView(kLockName));
        created->setStaleLockTime(0);
        if (!created->tryLock()) {
            return false;
        }
        lock = std::move(created);
        return true;
    }

    void write(const QString& document, const QString& text) {
        if (closed.load() || !prepare()) {
            return;
        }
        const QJsonObject object{{"path", document},
                                 {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                 {"disk", diskState(document)},
                                 {"text", text}};
        QSaveFile file(path + u'/' + backupName(document));
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
            file.commit();
        }
    }

    void remove(const QString& document) const {
        if (lock) {
            QFile::remove(path + u'/' + backupName(document));
        }
    }

    void clear() {
        if (lock) {
            lock->unlock();
            lock.reset();
            QDir(path).removeRecursively();
        }
    }

    const QString base;
    QString path;
    std::unique_ptr<QLockFile> lock;
    std::atomic_bool closed{false};
};

RecoverySession::RecoverySession(QString baseDirectory) : folder_(std::make_shared<Folder>(std::move(baseDirectory))) {}

// 排隊中的寫檔看到 closed 就跳過，所以這裡只等正在寫的那一份
// Queued writes skip once closed is set, so this waits only for the one in progress.
RecoverySession::~RecoverySession() {
    folder_->closed.store(true);
    recoveryPool()->start([folder = folder_] { folder->clear(); });
    recoveryPool()->waitForDone();
}

void RecoverySession::store(const QString& path, const QString& text) {
    if (!path.isEmpty() && text.size() <= kMaxChars) {
        recoveryPool()->start([folder = folder_, path, text] { folder->write(path, text); });
    }
}

void RecoverySession::discard(const QString& path) {
    recoveryPool()->start([folder = folder_, path] { folder->remove(path); });
}

void RecoverySession::waitForWrites() {
    recoveryPool()->waitForDone();
}

QList<RecoveredDocument> collectAbandonedBackups(const QString& baseDirectory) {
    const QDir base(baseDirectory);
    const QString pending = base.filePath(QLatin1StringView(kPendingName));
    const QStringList sessions = base.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const QString& session : sessions) {
        if (session != QLatin1StringView(kPendingName) && QDir().mkpath(pending)) {
            adoptSession(base.filePath(session), pending);
        }
    }
    QList<RecoveredDocument> documents;
    const auto files = QDir(pending).entryInfoList({QLatin1StringView(kBackupPattern)}, QDir::Files | QDir::NoSymLinks, QDir::Time);
    for (const QFileInfo& file : files.first(std::min<qsizetype>(files.size(), kMaxPending))) {
        if (auto document = readBackup(file.filePath())) {
            documents.append(std::move(*document));
        }
    }
    std::stable_sort(documents.begin(), documents.end(),
                     [](const RecoveredDocument& left, const RecoveredDocument& right) { return left.time > right.time; });
    return documents;
}

void removeBackups(const QList<RecoveredDocument>& documents) {
    for (const RecoveredDocument& document : documents) {
        QFile::remove(document.file);
    }
}

}  // namespace je
