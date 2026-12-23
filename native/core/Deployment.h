#pragma once

#include "core/RemoteHost.h"
#include "core/RemoteMirror.h"

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>

#include <atomic>

namespace je {

inline constexpr int kMaxDeploymentFiles = 500;
inline constexpr int kMaxDeploymentRecords = 20000;

/// 要上傳的檔案（相對於專案）與它們目前的「大小:修改時間」，上傳成功後寫回紀錄。
/// The files to upload, relative to the project, with their current "size:mtime" stamp written back
/// to the record after a successful upload.
struct DeploymentPlan {
    QStringList files;
    QHash<QString, QString> stamps;
    /// 隱藏、連結、超過 4 MiB 或遠端不允許的路徑 / Hidden, linked, over 4 MiB or otherwise not allowed remotely.
    int skipped = 0;
    bool limited = false;
};

QString deploymentStamp(qint64 size, qint64 modifiedMs);
QHash<QString, QString> readDeploymentRecord(const QByteArray& json);
QByteArray writeDeploymentRecord(const QHash<QString, QString>& record);

/// 只讀檔案資訊，請在工作執行緒呼叫。紀錄中「大小:修改時間」相同的檔案視為已上傳。
/// Reads file metadata only, so call it on a worker. A file whose "size:mtime" matches the record counts
/// as uploaded. synced 是遠端開發的鏡像紀錄：從遠端同步下來、本機沒改過的檔案也不必上傳。
/// synced is a remote development mirror's manifest: files synchronised from the remote and unchanged here need no
/// upload either.
DeploymentPlan planDeployment(const RemoteHost& host, const QStringList& relativeFiles,
                              const QHash<QString, QString>& record, const std::atomic_bool& cancel,
                              const MirrorManifest& synced = {});

/// 在遠端執行前要先上傳的檔案：known 之外，也看上傳過與同步過的檔案，所以專案索引還沒好也不會漏掉。
/// The files to upload before a remote run. Besides known it looks at every file uploaded or synchronised before, so
/// none is missed while the project index is not ready.
DeploymentPlan planRemoteRun(const RemoteHost& host, const QStringList& known, const QHash<QString, QString>& record,
                             const std::atomic_bool& cancel);

}  // namespace je
