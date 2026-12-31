#pragma once

#include "core/Checkpoints.h"
#include "core/GitParse.h"
#include "core/ReviewComments.h"
#include "core/ReviewHints.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <optional>

namespace je {

enum class ReviewProgress { None, New, Again, Restored };

/// 保護優先，其次是允許的範圍。只有保護規則時其他路徑皆可改。
/// Protected paths (-1) override allowed paths (1). Only a positive rule can exclude other paths (0).
int scopeMatch(const QStringList& scope, const QString& path);

/// 審查：兩棵樹之間的所有修改，以及使用者看過哪些。看過的狀態記的是修改內容的雜湊，所以同一處再被改，就又是沒看過。
/// A review: every change between two trees, and which ones the user has seen. What was seen is remembered by a hash of the
/// change itself, so a place that is changed again counts as unseen again.
struct ReviewHunk {
    /// 整個檔案算一處時（二進位檔、只改名、太大）是空的範圍 / An empty range when the whole file is one change, as for a
    /// binary file, a plain rename or a file too large to compare.
    DiffHunk range;
    QByteArray id;

    bool operator==(const ReviewHunk&) const = default;
};

struct ReviewFile {
    TreeChange change;
    QList<ReviewHunk> hunks;  ///< 至少一處 / At least one.
    bool whole = false;
    /// 從路徑與文字就看得出來的 / Those that show from the path and the texts alone.
    QList<ReviewHint> hints;
    ReviewProgress progress = ReviewProgress::None;
    int scope = 1;

    bool operator==(const ReviewFile&) const = default;
};

enum class ReviewBase {
    LastReviewed,  ///< 上次看完之後；從來沒看完過就用上次提交 / Since the last review; the last commit when there was none.
    LastCommit,
    ForkPoint,
    Point,
};

struct ReviewRequest {
    ReviewBase base = ReviewBase::LastReviewed;
    QString tree;  ///< Point 用 / For Point.
    QDateTime handoffTime = {};  ///< 同一棵樹可以交辦多次 / The same tree can be handed off more than once.
    QString confirmedTree = {};
    QStringList scope = {};

    bool operator==(const ReviewRequest&) const = default;
};

struct ReviewTexts {
    QString before;
    QString after;
    bool valid = false;
};

/// 哪些修改不必看過也算看過 / Which changes count as seen without a look.
struct SeenRule {
    bool own = true;
    bool space = false;

    bool operator==(const SeenRule&) const = default;
};
/// 使用者選的規則 / The rule that the user chose.
SeenRule savedSeenRule();

struct Review {
    ReviewRequest request;
    QString from;
    QString to;
    QList<ReviewFile> files;
    QSet<QByteArray> seen;
    /// 使用者自己改的，或看過之後自己又改過的 / Those the user made, or changed further after having seen them.
    QSet<QByteArray> own;
    /// 只改了沒有意義的空白 / Those that change only meaningless space.
    QSet<QByteArray> space;
    // 可以選的比較基準 / The bases that can be chosen.
    QList<Checkpoint> points;
    /// 只在比較基準是它時才有；選單上的另外用 forkPoint 查 / Only set when it is the base; the menu's own comes from forkPoint.
    std::optional<ForkPoint> fork;
    /// 實際用的「上次看完」；沒有值表示改用上次提交 / The last review that was used; without one, the last commit was.
    std::optional<Checkpoint> reviewed;
    QString error;
    /// 有新檔案太大、太多或讀不到，沒有列進來 / Some new files are missing here: too large, too many or unreadable.
    bool skippedFiles = false;
    /// 第一個還沒看完的檔案和同一份比較中放得下的文字 / First unfinished file and a bounded set of texts from this comparison.
    QString firstPath;
    QHash<QString, ReviewTexts> previews;
    int outside = 0;
    /// 已處理意見要再確認的位置，0 表示無法唯一定位 / One-based lines to recheck, or zero for ambiguous locations.
    QHash<int, int> reconsider;

    bool isSeen(const QByteArray& id, SeenRule rule) const { return seen.contains(id) || (rule.own && own.contains(id)) || (rule.space && space.contains(id)); }
};

/// 顯示與比較用的文字：換行統一成 \n，會讓一行變兩行的字元換成看得見的符號
/// Text for showing and comparing: \n line endings, and characters that would split a line replaced by visible signs.
QString reviewText(const QByteArray& bytes);
/// 依序比對磁碟內容，無法核對的意見不列入 / Match comments to files on disk, omitting unverified locations.
QHash<int, int> locateReviewComments(const CheckpointStore& store, const QList<ReviewComment>& open);
/// 用基準版本的行號區分相同的修改，避免還原其中一處後其他處的識別碼跟著改變。
/// Use the base line to distinguish equal edits so reverting one leaves the other ids intact.
QList<ReviewHunk> reviewHunks(const QString& path, const QString& before, const QString& after);
/// 改過的範圍；整個檔案算一處時是空的 / The changed ranges; none when the whole file is one change.
QList<DiffHunk> ranges(const ReviewFile& file);
/// 從磁碟上的內容拿掉一處修改，保留編碼與換行。檔案在審查之後又改過也找得到它；找不到就回傳空值。
/// Take one change out of the content on disk, keeping its encoding and line endings. It is found even if the file changed
/// again after the review was made; nothing is returned when it is no longer there.
std::optional<QByteArray> withoutHunk(const QByteArray& disk, const QString& path, const QString& before, const QByteArray& id);

// 以下在工作執行緒執行 / The following run on a worker.

Review readReview(const CheckpointStore& store, const ReviewRequest& request, const QList<ReviewComment>& comments = {});
ReviewTexts readReviewTexts(const CheckpointStore& store, const TreeChange& change);
bool saveSeen(const CheckpointStore& store, const QSet<QByteArray>& seen);
/// 記下這個檔案看過的內容，使用者之後在同一處再改，也不必重看一次。texts 無效時自己讀
/// Remember what was seen of this file, so that the user's own edits to it later need no second look. Reads the texts itself when they are
/// not valid.
void recordSeenTexts(const CheckpointStore& store, const TreeChange& change, ReviewTexts texts, const QSet<QByteArray>& seen);
/// 這棵樹都看完了：記下檢查點，之後從它開始比 / All of this tree is reviewed: record it and compare from it next time.
std::optional<Checkpoint> finishReview(const CheckpointStore& store, const QString& tree);

/// 還原前的內容，復原時用 / What a file held before a revert, for undoing it.
struct RevertedFile {
    QString path;
    std::optional<QByteArray> before;
    std::optional<QByteArray> after;
};

struct RevertResult {
    QList<RevertedFile> files;
    QString error;
};

/// 還原一處修改。先記檢查點，磁碟上的內容和審查時對不上就不動任何檔案。
/// Revert one change. A checkpoint is taken first, and nothing is touched when the disk does not match what was reviewed.
RevertResult revertReviewed(const CheckpointStore& store, const ReviewFile& file, const QByteArray& id);
/// 復原上一次還原；檔案之後又改過就不動 / Undo a revert, unless the files changed since.
QString undoRevert(const CheckpointStore& store, const QList<RevertedFile>& files);

}  // namespace je
