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
                              const QHash<QString, QString>& record, const std::atomic_bool& cancel) {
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
        if (record.value(relative) == stamp) {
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

}  // namespace je
