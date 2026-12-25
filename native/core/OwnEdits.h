#pragma once

#include "core/GitParse.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QSet>
#include <QString>

namespace je {

struct CheckpointStore;

/// 使用者自己改過、看過或還原過的內容。審查時把它們套到比較的起點上，剩下的差異就是別人改的；
/// 有衝突的地方（別人也改了同一處）保持原樣，所以寧可多看一次，也不會漏看。
///
/// What the user changed, saw or reverted. A review applies it to the version it compares with, and what still differs was
/// changed by somebody else. Places that conflict, because somebody else changed them too, are left as they were, so a change
/// may be shown once too often but is never missed.
struct OwnEdit {
    enum class Kind {
        Typed,     ///< 在編輯器裡改了並存檔 / Changed in the editor and saved.
        Seen,      ///< 在審查裡標記看過 / Marked as seen in the review.
        Reverted,  ///< 在審查裡還原 / Reverted in the review.
    };

    QString before;
    QString after;
    Kind kind = Kind::Typed;

    bool operator==(const OwnEdit&) const = default;
};

/// 存檔前後磁碟上的內容 / What was on disk before and after a save.
struct SavedText {
    QByteArray before;
    QByteArray after;
};

/// 比這更大的檔案不記 / Larger files are not recorded.
inline constexpr qint64 kMaxOwnBytes = 1024 * 1024;

/// 接上一筆修改；連續的存檔合成一筆，中間沒有別人改過 / Adds an edit. Consecutive saves become one, as nobody else changed
/// anything in between.
void appendOwnEdit(QList<OwnEdit>& edits, OwnEdit edit);
/// 把這些修改套到 base 上，衝突的地方保留 base / Applies the edits to base, which wins where they conflict.
QString withOwnEdits(const QString& base, const QList<OwnEdit>& edits);
/// changes（before 到 after 的差異）裡，哪幾處完全來自這些修改 / Which of changes, the differences from before to after, come
/// from these edits alone.
QSet<int> ownChanges(const QString& before, const QString& after, const QList<DiffHunk>& changes, const QList<OwnEdit>& edits);
/// after 去掉其中幾處修改 / The text of after without some of the changes.
QString withoutChanges(const QString& before, const QString& after, const QList<DiffHunk>& changes);

// 以下在工作執行緒執行；path 相對於倉庫根目錄 / The following run on a worker. path is relative to the repository root.

/// 檔案在這個倉庫裡的路徑；不在裡面是空的 / A file's path in this repository; empty when it is not inside.
QString pathInStore(const CheckpointStore& store, const QString& file);
QList<OwnEdit> readOwnEdits(const CheckpointStore& store, const QString& path);
void recordOwnEdit(const CheckpointStore& store, const QString& path, OwnEdit edit);
void recordSaves(const CheckpointStore& store, const QString& file, const QList<SavedText>& saves);
/// 還原又復原：拿掉還原那一筆，那一處回到還沒看過 / A revert was undone: drop it, which makes the place unseen again.
void dropRevert(const CheckpointStore& store, const QString& path, const OwnEdit& revert);
/// 看完了，從頭記起 / The review is finished, so start over.
void clearOwnEdits(const CheckpointStore& store);
/// 刪掉很久沒動的 / Remove those that were not touched for a long time.
void pruneOwnEdits(const CheckpointStore& store, const QDateTime& now);

}  // namespace je
