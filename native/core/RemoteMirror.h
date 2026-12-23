#pragma once

#include "core/RemoteJobs.h"

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>

namespace je {

/// 遠端開發：遠端專案在本機的鏡像。每個檔案記下遠端的「大小:修改時間」與上次同步時的內容雜湊，
/// 本機改過（雜湊不同）的檔案絕不被遠端版本覆蓋。
/// Remote development: a local mirror of a remote project. Each file records the remote "size:mtime" and the
/// hash of its content at the last sync, so a file changed locally (different hash) is never overwritten by the
/// remote version.
struct MirrorRecord {
    QString remoteStamp;
    QByteArray hash;
    /// 寫進鏡像當下的本機「大小:修改時間」；相同時不必重算雜湊 / The local "size:mtime" right after writing the mirror;
    /// while it matches, the hash need not be computed again.
    QString localStamp{};

    friend bool operator==(const MirrorRecord&, const MirrorRecord&) = default;
};

using MirrorManifest = QHash<QString, MirrorRecord>;

QByteArray writeMirrorManifest(const MirrorManifest& manifest);
MirrorManifest readMirrorManifest(const QByteArray& json);
QString mirrorStamp(const RemoteEntry& entry);
/// 鏡像的紀錄檔，放在鏡像資料夾旁邊 / The mirror's manifest, kept next to the mirror folder.
QString mirrorManifestPath(const QString& mirror);
/// 讀磁碟，請在工作執行緒呼叫 / Reads the disk, so call it on a worker.
MirrorManifest loadMirrorManifest(const QString& path);
/// 本機檔案和上次同步時一樣（遠端已經有這份內容）/ Whether the local file is as it was at the last sync, so the remote
/// already has this content.
bool mirrorFileUnchanged(const MirrorRecord& record, const QString& path, const QString& stamp);

struct MirrorPlan {
    QStringList downloads;
    QStringList removals;
    int oversized = 0;
};

/// 遠端清單被截斷時不刪任何東西 / Nothing is removed when the remote listing was truncated.
MirrorPlan planMirror(const QList<RemoteEntry>& remote, bool truncated, const MirrorManifest& manifest);

/// 依大小把要下載的檔案分批，每批不超過 Fetch 的檔數與位元組上限。
/// Split the downloads into batches within Fetch's file and byte limits.
QList<QStringList> mirrorBatches(const QStringList& downloads, const QHash<QString, qint64>& sizes);

struct MirrorOutcome {
    QString error;
    int written = 0;
    int unchanged = 0;
    int removed = 0;
    int failed = 0;
    bool truncated = false;
    /// 本機有修改、所以保留本機版本的檔案 / Files kept as they are because they changed locally.
    QStringList conflicts;
    /// 換成遠端版本的檔案 / Files replaced by the remote version.
    QStringList downloaded;
};

/// 只在工作執行緒呼叫：把一個遠端檔案寫進鏡像 / Worker only: write one remote file into the mirror.
void applyMirrorFile(const QString& root, const QString& path, const QByteArray& data, const QString& stamp,
                     MirrorManifest& manifest, MirrorOutcome& outcome);
/// 只在工作執行緒呼叫：遠端已刪除的檔案，本機沒改過才刪 / Worker only: a file deleted remotely is removed
/// locally only when unchanged.
void removeMirrorFile(const QString& root, const QString& path, MirrorManifest& manifest, MirrorOutcome& outcome);

/// 只在工作執行緒呼叫：列出遠端、分批下載、套用並寫回紀錄檔。progress 回報 (完成, 總數)。
/// Worker only: list the remote, download in batches, apply, and write the manifest back. progress reports (done, total).
MirrorOutcome syncRemoteMirror(const RemoteHost& host, const QString& manifestPath, const std::atomic_bool& cancel,
                               const std::function<void(int, int)>& progress = {});

}  // namespace je
