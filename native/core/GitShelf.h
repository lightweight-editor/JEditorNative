#pragma once

#include "core/GitWorker.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// PyCharm 的 Shelf：一份具名的修補檔，放在設定資料夾裡專案專屬的位置，不放進倉庫。
/// PyCharm's Shelf: a named patch kept in the project's folder under the settings directory, never
/// inside the repository.
struct ShelfEntry {
    QString folder;     ///< 這份擱置的資料夾（絕對路徑）/ The shelf's own folder, absolute.
    QString name;
    QDateTime created;  ///< UTC
    QStringList files;  ///< 倉庫內的相對路徑 / Repository-relative paths.
    bool operator==(const ShelfEntry&) const = default;
};

inline constexpr char kShelfPatchFile[] = "shelved.patch";
inline constexpr char kShelfMetadataFile[] = "shelf.json";

/// 某倉庫的擱置資料夾：<設定資料夾>/shelf/<專案雜湊> / A repository's shelf folder under the settings.
QString shelfDirectory(const QString& configDirectory, const QString& repositoryRoot);

/// 資料夾名稱：時間在前所以依名稱排序就是依時間；名稱只留安全字元。
/// The folder name: the time comes first so name order is time order; the name keeps safe characters only.
QString shelfFolderName(const QString& name, const QDateTime& created);

QByteArray serializeShelf(const ShelfEntry& entry);
/// 解析 shelf.json；格式不對時回傳空 / Parse shelf.json; nothing when it is malformed.
std::optional<ShelfEntry> parseShelf(const QByteArray& json, const QString& folder);

/// 列出所有擱置，新的在前；略過損壞或沒有修補檔的資料夾。在背景執行緒呼叫。
/// Every shelf, newest first, skipping broken folders or ones without a patch. Call on a worker.
QList<ShelfEntry> listShelves(const QString& directory);
bool writeShelfMetadata(const ShelfEntry& entry);
std::optional<QByteArray> readShelfPatch(const ShelfEntry& entry);
bool deleteShelf(const ShelfEntry& entry);

/// 修補檔中 diff --git 標頭的路徑（b/ 那一邊，刪除時為 a/）/ The paths of the patch's diff --git headers.
QStringList patchFilePaths(const QByteArray& patch);
/// 修補檔中某一個檔案的段落 / The section of the patch for one file.
QByteArray patchSection(const QByteArray& patch, const QString& path);

struct ShelveRequest {
    QString directory;
    QString name;
    QString head;
    QList<GitFileStatus> files;
    QDateTime created = QDateTime::currentDateTimeUtc();
};

struct ShelveResult {
    bool ok = false;
    QString error;
    ShelfEntry entry;
};

/// 在寫入佇列上呼叫：先存修補檔並確認它能反向套用，才把檔案還原成 HEAD。
/// Called on the write lane: save the patch and confirm it reverse-applies before restoring the files to HEAD.
ShelveResult shelveChanges(const GitContext& context, const ShelveRequest& request);

struct UnshelveResult {
    bool ok = false;       ///< 修補檔已套用（可能有衝突）/ The patch went in, perhaps with conflicts.
    bool clean = false;    ///< 沒有衝突 / Without conflicts.
    bool removed = false;  ///< 擱置已刪除 / The shelf was deleted.
    QString output;
};

/// 先直接套用；不行再用 --3way。只有乾淨套用且 removeApplied 時才刪除擱置。
/// Apply directly, then with --3way. The shelf is deleted only after a clean apply with removeApplied.
UnshelveResult unshelveChanges(const GitContext& context, const ShelfEntry& entry, bool removeApplied);

}  // namespace je
