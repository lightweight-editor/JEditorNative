#pragma once

#include "core/GitWorker.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// 衝突檔案在某一邊的變更 / What one side did to a conflicted file.
enum class ConflictChange { Modified, Added, Deleted };

/// 兩邊各自的變更；Yours 是索引第 2 階段（ours），Theirs 是第 3 階段。
/// What each side did; Yours is index stage 2 (ours), Theirs is stage 3.
struct ConflictSides {
    ConflictChange yours = ConflictChange::Modified;
    ConflictChange theirs = ConflictChange::Modified;
    bool operator==(const ConflictSides&) const = default;
};

/// 由 porcelain v2 未合併紀錄的 XY 字母（DD AU UD UA DU AA UU）判斷兩邊的變更。
/// Tell both sides' changes from the XY letters of a porcelain v2 unmerged record (DD AU UD UA DU AA UU).
ConflictSides conflictSides(char index, char worktree);

/// 兩邊都還有檔案時才能三方合併；刪除與修改的衝突只能選一邊。
/// A three-way merge needs the file on both sides; a delete/modify conflict can only take one side.
inline bool canMergeConflict(const ConflictSides& sides) {
    return sides.yours != ConflictChange::Deleted && sides.theirs != ConflictChange::Deleted;
}

enum class ConflictSide { Yours, Theirs };

/// 以一邊解決衝突的 git 引數：那一邊有檔案時先 checkout --ours／--theirs 再 add，沒有時 git rm。
/// The git arguments that resolve a conflict with one side: checkout --ours/--theirs then add when that
/// side has the file, git rm when it does not.
QList<QStringList> conflictResolutionCommands(const QString& path, ConflictSide side, bool sideHasFile);

/// `git ls-files --unmerged -z` 中一個路徑的各階段：0 是共同祖先、1 是 Yours、2 是 Theirs；缺少的階段為空。
/// The stages of one path in `git ls-files --unmerged -z`: 0 is the common ancestor, 1 Yours and 2
/// Theirs; a missing stage is empty.
struct ConflictStages {
    static constexpr int kBase = 0;
    static constexpr int kYours = 1;
    static constexpr int kTheirs = 2;
    static constexpr int kCount = 3;
    QByteArray object[kCount];
    QByteArray mode[kCount];
    bool isEmpty() const;
    bool has(int stage) const { return !object[stage].isEmpty(); }
};

ConflictStages parseUnmergedStages(const QByteArray& output);

/// 僅限背景工作。逐一以一邊解決衝突；遇到已不在衝突中的檔案就停下並回傳錯誤。
/// Worker threads only. Resolve each path with one side; stops with an error at a path that is no
/// longer conflicted.
QString resolveConflicts(const GitContext& context, const QStringList& paths, ConflictSide side);

/// 合併所需的三個版本，換行已統一成 \n / The three versions a merge needs, with \n line endings.
struct MergeVersions {
    QString base;
    QString yours;
    QString theirs;
    bool hasBase = false;
    bool crlf = false;
    QString error;
};

/// 僅限背景工作。由索引讀出三個階段；連結、子模組、二進位或非 UTF-8 的檔案回報錯誤。
/// Worker threads only. Read the three stages from the index; links, submodules, binary and
/// non-UTF-8 files report an error.
MergeVersions loadMergeVersions(const GitContext& context, const QString& path);

/// 僅限背景工作。確認檔案仍在衝突中，以 QSaveFile 寫入結果後 git add。
/// Worker threads only. Check the file is still conflicted, write the result with QSaveFile, then git add.
QString writeMergeResult(const GitContext& context, const QString& path, const QString& text, bool crlf);

/// 三方合併的一段；各邊的 start 是該版本中從 0 起算的行。
/// One chunk of a three-way merge; each start is a 0-based line in that version.
struct MergeChunk {
    enum class Kind { Unchanged, Yours, Theirs, Both, Conflict };
    Kind kind = Kind::Unchanged;
    QStringList base;
    QStringList yours;
    QStringList theirs;
    int baseStart = 0;
    int yoursStart = 0;
    int theirsStart = 0;

    bool changed() const { return kind != Kind::Unchanged; }
    /// 自動合併的內容；衝突沒有自動結果，回傳 base / The automatic result; a conflict has none and gives base.
    QStringList merged() const;
};

struct ThreeWayMerge {
    QList<MergeChunk> chunks;
    /// 差異太大時整段視為一塊 / A large difference was grouped into one block.
    bool coarse = false;
    int conflicts() const;
};

/// diff3 式的三方合併：只有一邊改或兩邊改得一樣就自動採用，兩邊重疊或相鄰的不同變更標為衝突。
/// A diff3-style merge: a change made by one side, or identically by both, is taken automatically;
/// different changes that overlap or touch are marked as a conflict.
ThreeWayMerge mergeThreeWay(const QString& base, const QString& yours, const QString& theirs);

/// 衝突標記上的名稱；withBase 時加上 ||||||| 共同祖先段（diff3 樣式）。
/// The names on the conflict markers; withBase adds the ||||||| common-ancestor section (diff3 style).
struct ConflictMarkerLabels {
    QString yours;
    QString base;
    QString theirs;
    bool withBase = false;
};

/// 合併結果的文字，衝突以 <<<<<<< ======= >>>>>>> 標出 / The merged text with conflicts marked.
QString mergedText(const ThreeWayMerge& merge, const ConflictMarkerLabels& labels);

/// 解析工作檔裡的衝突標記（含 diff3 的 ||||||| 段）；沒有收尾的標記當成一般文字。
/// Parse the conflict markers in a working-tree file, diff3's ||||||| section included; an unfinished
/// marker block is read as plain text.
ThreeWayMerge parseConflictMarkers(const QString& text);

}  // namespace je
