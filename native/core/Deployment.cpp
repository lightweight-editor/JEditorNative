#include "core/Deployment.h"

#include "core/RemoteJobs.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

namespace je {

QString deploymentStamp(qint64 size, qint64 modifiedMs) {
    return QStringLiteral("%1:%2").arg(size).arg(modifiedMs);
}

QHash<QString, QString> readDeploymentRecord(const QByteArray& json) {
    QHash<QString, QString> record;
    const QJsonObject object = QJsonDocument::fromJson(json).object();
    for (auto it = object.begin(); it != object.end() && record.size() < kMaxDeploymentRecords; ++it) {
        if (it.value().isString() && remoteRelativePathAllowed(it.key())) {
            record.insert(it.key(), it.value().toString());
        }
    }
    return record;
}

QByteArray writeDeploymentRecord(const QHash<QString, QString>& record) {
    QJsonObject object;
    for (auto it = record.cbegin(); it != record.cend() && object.size() < kMaxDeploymentRecords; ++it) {
        object.insert(it.key(), it.value());
    }
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

DeploymentPlan planDeployment(const RemoteHost& host, const QStringList& relativeFiles,
                              const QHash<QString, QString>& record, const std::atomic_bool& cancel,
                              const MirrorManifest& synced) {
    DeploymentPlan plan;
    const QDir project(host.project);
    for (const QString& file : relativeFiles) {
        if (cancel.load(std::memory_order_relaxed)) {
            return {};
        }
        const QString relative = QDir::fromNativeSeparators(file);
        // 遠端只接受可攜名稱（不含隱藏檔）；連結與過大的檔案不上傳
        // The remote side accepts portable names only, without hidden files. Links and oversized files stay local.
        const QFileInfo info(project.filePath(relative));
        if (!remoteRelativePathAllowed(relative) || !info.isFile() || info.isSymLink() || info.size() > RemoteRequest::kMaxBytes) {
            ++plan.skipped;
            continue;
        }
        const QString stamp = deploymentStamp(info.size(), info.lastModified().toMSecsSinceEpoch());
        // 上傳過的檔案以上傳紀錄為準：之後改回同步時的內容，遠端仍是上傳的那一份。
        // An uploaded file goes by the upload record: when it is changed back to its synchronised content, the remote
        // still holds the uploaded one.
        const auto uploaded = record.constFind(relative);
        const auto mirrored = uploaded == record.cend() ? synced.constFind(relative) : synced.cend();
        if (uploaded != record.cend() ? *uploaded == stamp
                                      : mirrored != synced.cend() && mirrorFileUnchanged(*mirrored, info.filePath(), stamp)) {
            continue;
        }
        if (plan.files.size() >= kMaxDeploymentFiles) {
            plan.limited = true;
            break;
        }
        plan.files.append(relative);
        plan.stamps.insert(relative, stamp);
    }
    return plan;
}

DeploymentPlan planRemoteRun(const RemoteHost& host, const QStringList& known, const QHash<QString, QString>& record,
                             const std::atomic_bool& cancel) {
    const MirrorManifest synced = loadMirrorManifest(mirrorManifestPath(host.project));
    QSet<QString> files(known.cbegin(), known.cend());
    files.unite(QSet<QString>(record.keyBegin(), record.keyEnd()));
    files.unite(QSet<QString>(synced.keyBegin(), synced.keyEnd()));
    return planDeployment(host, QStringList(files.cbegin(), files.cend()), record, cancel, synced);
}

}  // namespace je
