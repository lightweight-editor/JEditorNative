#include "core/RemoteMirror.h"

#include "core/Deployment.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <optional>

namespace je {

namespace {

constexpr qsizetype kMaxManifestBytes = 8 * 1024 * 1024;

QString tr(const char* text) {
    return QCoreApplication::translate("RemoteMirror", text);
}

QByteArray hashOf(const QByteArray& data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

std::optional<QByteArray> localHash(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > RemoteRequest::kMaxBytes) {
        return std::nullopt;
    }
    return hashOf(file.readAll());
}

QString localStamp(const QString& path) {
    const QFileInfo info(path);
    return deploymentStamp(info.size(), info.lastModified().toMSecsSinceEpoch());
}

// 鏡像裡不能有連結：寫入前逐層確認 / The mirror must hold no links: check each level before writing.
bool plainPath(const QString& root, const QString& path) {
    QString current = root;
    for (const QString& part : path.split(u'/')) {
        current += u'/' + part;
        const QFileInfo info(current);
        if (info.isSymLink() || info.isJunction()) {
            return false;
        }
    }
    return true;
}

bool writeFile(const QString& path, const QByteArray& data) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        return false;
    }
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

}  // namespace

QByteArray writeMirrorManifest(const MirrorManifest& manifest) {
    QJsonObject files;
    for (auto it = manifest.cbegin(); it != manifest.cend(); ++it) {
        QJsonObject record{{"remote", it->remoteStamp}, {"hash", QString::fromLatin1(it->hash)}};
        if (!it->localStamp.isEmpty()) {
            record.insert("local", it->localStamp);
        }
        files.insert(it.key(), record);
    }
    return QJsonDocument(QJsonObject{{"version", 1}, {"files", files}}).toJson(QJsonDocument::Compact);
}

MirrorManifest readMirrorManifest(const QByteArray& json) {
    MirrorManifest manifest;
    if (json.size() > kMaxManifestBytes) {
        return manifest;
    }
    const QJsonObject files = QJsonDocument::fromJson(json).object().value("files").toObject();
    for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
        if (remoteRelativePathAllowed(it.key())) {
            const QJsonObject record = it.value().toObject();
            manifest.insert(it.key(), {record.value("remote").toString(), record.value("hash").toString().toLatin1(),
                                       record.value("local").toString()});
        }
    }
    return manifest;
}

QString mirrorManifestPath(const QString& mirror) {
    return QFileInfo(mirror).absolutePath() + QStringLiteral("/manifest.json");
}

MirrorManifest loadMirrorManifest(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? readMirrorManifest(file.read(kMaxManifestBytes + 1)) : MirrorManifest();
}

bool mirrorFileUnchanged(const MirrorRecord& record, const QString& path, const QString& stamp) {
    return record.localStamp == stamp || localHash(path) == record.hash;
}

QString mirrorStamp(const RemoteEntry& entry) {
    return QStringLiteral("%1:%2").arg(entry.size).arg(entry.modified);
}

MirrorPlan planMirror(const QList<RemoteEntry>& remote, bool truncated, const MirrorManifest& manifest) {
    MirrorPlan plan;
    QSet<QString> present;
    for (const RemoteEntry& entry : remote) {
        present.insert(entry.name);
        if (entry.size > RemoteRequest::kMaxBytes) {
            ++plan.oversized;
        } else if (manifest.value(entry.name).remoteStamp != mirrorStamp(entry)) {
            plan.downloads.append(entry.name);
        }
    }
    if (!truncated) {
        for (auto it = manifest.cbegin(); it != manifest.cend(); ++it) {
            if (!present.contains(it.key())) {
                plan.removals.append(it.key());
            }
        }
        plan.removals.sort();
    }
    return plan;
}

QList<QStringList> mirrorBatches(const QStringList& downloads, const QHash<QString, qint64>& sizes) {
    QList<QStringList> batches;
    qint64 bytes = 0;
    for (const QString& path : downloads) {
        const qint64 size = sizes.value(path);
        if (batches.isEmpty() || batches.last().size() >= RemoteRequest::kMaxFetchFiles || bytes + size > RemoteRequest::kMaxFetchBytes) {
            batches.append(QStringList());
            bytes = 0;
        }
        batches.last().append(path);
        bytes += size;
    }
    return batches;
}

void applyMirrorFile(const QString& root, const QString& path, const QByteArray& data, const QString& stamp,
                     MirrorManifest& manifest, MirrorOutcome& outcome) {
    const QString local = root + u'/' + path;
    if (!remoteRelativePathAllowed(path) || !plainPath(root, path)) {
        ++outcome.failed;
        return;
    }
    const QByteArray incoming = hashOf(data);
    if (QFileInfo::exists(local)) {
        const auto current = localHash(local);
        if (current == incoming) {
            manifest.insert(path, {stamp, incoming, localStamp(local)});
            ++outcome.unchanged;
            return;
        }
        // 上次同步後本機改過：保留本機版本，下次同步會再比對 / Changed locally since the last sync: keep it; the next sync compares again.
        if (!current || !manifest.contains(path) || manifest.value(path).hash != *current) {
            outcome.conflicts.append(path);
            return;
        }
    }
    if (!writeFile(local, data)) {
        ++outcome.failed;
        return;
    }
    manifest.insert(path, {stamp, incoming, localStamp(local)});
    outcome.downloaded.append(path);
    ++outcome.written;
}

void removeMirrorFile(const QString& root, const QString& path, MirrorManifest& manifest, MirrorOutcome& outcome) {
    const QString local = root + u'/' + path;
    const MirrorRecord record = manifest.take(path);
    if (!QFileInfo::exists(local)) {
        return;
    }
    if (plainPath(root, path) && localHash(local) == record.hash && QFile::remove(local)) {
        ++outcome.removed;
    } else {
        outcome.conflicts.append(path);
    }
}

namespace {

struct MirrorJob {
    const RemoteHost& host;
    const std::atomic_bool& cancel;
    const std::function<void(int, int)>& progress;
    QHash<QString, qint64> sizes;
    QHash<QString, QString> stamps;
};

// 分批下載並套用；遇到連線錯誤就停 / Download in batches and apply; stop at a connection error.
void downloadInto(const MirrorJob& job, const QStringList& downloads, MirrorManifest& manifest, MirrorOutcome& outcome) {
    int done = 0;
    for (const QStringList& batch : mirrorBatches(downloads, job.sizes)) {
        if (job.cancel.load()) {
            return;
        }
        RemoteRequest fetch{job.host, RemoteRequest::Action::Fetch, {}};
        fetch.paths = batch;
        const RemoteResult result = startRemoteRequest(fetch).result();
        if (!result.error.isEmpty()) {
            outcome.error = result.error;
            return;
        }
        for (const FetchedFile& file : result.fetched) {
            if (file.error.isEmpty()) {
                applyMirrorFile(job.host.project, file.path, file.data, job.stamps.value(file.path), manifest, outcome);
            } else {
                ++outcome.failed;
            }
        }
        done += static_cast<int>(batch.size());
        if (job.progress) {
            job.progress(done, static_cast<int>(downloads.size()));
        }
    }
}

}  // namespace

MirrorOutcome syncRemoteMirror(const RemoteHost& host, const QString& manifestPath, const std::atomic_bool& cancel,
                               const std::function<void(int, int)>& progress) {
    MirrorOutcome outcome;
    const RemoteResult tree = startRemoteRequest({host, RemoteRequest::Action::Tree, {}}).result();
    if (!tree.error.isEmpty() || cancel.load()) {
        outcome.error = tree.error;
        return outcome;
    }
    MirrorManifest manifest = loadMirrorManifest(manifestPath);
    const MirrorPlan plan = planMirror(tree.files, tree.truncated, manifest);
    MirrorJob job{host, cancel, progress, {}, {}};
    for (const RemoteEntry& entry : tree.files) {
        job.sizes.insert(entry.name, entry.size);
        job.stamps.insert(entry.name, mirrorStamp(entry));
    }
    downloadInto(job, plan.downloads, manifest, outcome);
    if (outcome.error.isEmpty() && !cancel.load()) {
        for (const QString& path : plan.removals) {
            removeMirrorFile(host.project, path, manifest, outcome);
        }
    }
    outcome.truncated = tree.truncated;
    QSaveFile save(manifestPath);
    if (!save.open(QIODevice::WriteOnly) || save.write(writeMirrorManifest(manifest)) < 0 || !save.commit()) {
        outcome.error = outcome.error.isEmpty() ? tr("Could not save the mirror record.") : outcome.error;
    }
    return outcome;
}

}  // namespace je
