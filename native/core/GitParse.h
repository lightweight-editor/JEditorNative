#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// `git status --porcelain=v2` 的一個檔案。index／worktree 是 X／Y 狀態字元，'.' 表示未變更。
/// One file of `git status --porcelain=v2`. index and worktree are the X and Y status letters; '.'
/// means unchanged.
struct GitFileStatus {
    QString path;          ///< 相對於倉庫根目錄，以 / 分隔 / Relative to the repository root, '/'-separated.
    QString originalPath;  ///< 改名前的路徑，沒改名時為空 / The path before a rename, empty otherwise.
    char index = '.';
    char worktree = '.';
    bool untracked = false;
    bool conflicted = false;
    bool submodule = false;

    bool isStaged() const { return !untracked && !conflicted && index != '.'; }
    /// 只存在於索引、不在 HEAD 裡的新檔 / A new file that is in the index but not in HEAD.
    bool isAdded() const { return index == 'A'; }
};

/// 分支資訊與變更檔案 / Branch information and the changed files.
struct GitStatus {
    QString branch;    ///< 分離 HEAD 時為空 / Empty on a detached HEAD.
    QString upstream;
    QString headOid;   ///< 還沒有任何提交時為空 / Empty before the first commit.
    int ahead = 0;
    int behind = 0;
    QList<GitFileStatus> files;
};

/// 解析 `git status --porcelain=v2 --branch -z` 的輸出 / Parse `git status --porcelain=v2 --branch -z`.
GitStatus parseGitStatus(const QByteArray& output);

/// 一個分支 / One branch.
struct GitBranch {
    QString name;      ///< 本地為 main，遠端為 origin/main / main for a local branch, origin/main for a remote one.
    QString upstream;
    bool remote = false;
    bool current = false;
};

/// 解析 `git branch -a --format=%(HEAD)%00%(refname)%00%(upstream:short)` 的輸出；略過 origin/HEAD 這類別名。
/// Parse `git branch -a --format=%(HEAD)%00%(refname)%00%(upstream:short)`, leaving out aliases such
/// as origin/HEAD.
QList<GitBranch> parseGitBranches(const QByteArray& output);

/// 正在進行、需要使用者收尾的操作 / An operation in progress that the user has to finish.
enum class GitOperation { None, Rebase, Merge, CherryPick, Revert };

/// 由 .git 資料夾裡的標記檔判斷 / Tell from the marker files in the .git directory.
GitOperation detectGitOperation(const QString& gitDir);

/// 行號區的變更標記種類 / The kind of a change marker in the gutter.
enum class LineChangeKind { Added, Modified, Deleted };

/// 一段變更：line 是新內容中從 0 起算的行；Deleted 的 count 為 0，標記畫在 line 那行的上緣。
/// One change: line is the 0-based line in the new content; a Deleted change has count 0 and is
/// marked at the top edge of that line.
struct LineChange {
    int line = 0;
    int count = 0;
    LineChangeKind kind = LineChangeKind::Modified;

    bool operator==(const LineChange&) const = default;
};

/// 逐行比較 base 與 current（Myers 演算法）。差異超過 maxDifferences 時放棄並回傳空清單，
/// 免得整個檔案被改寫時在介面執行緒上算太久。
/// Compare base and current line by line (Myers' algorithm). Gives up with an empty list once there
/// are more than maxDifferences differences, so a rewritten file never costs long on the UI thread.
QList<LineChange> diffLines(const QStringList& base, const QStringList& current, int maxDifferences);

/// 一段差異在兩邊的範圍（行從 0 起算）/ One difference with its range on both sides (0-based lines).
struct DiffHunk {
    int baseStart = 0;
    int baseCount = 0;
    int currentStart = 0;
    int currentCount = 0;
    bool operator==(const DiffHunk&) const = default;
};

/// 和 diffLines 一樣的比較，但保留 base 那一邊的範圍：還原一段變更與並排差異都需要它。
/// The same comparison as diffLines, keeping the base side's range too: rolling back one change and
/// the side-by-side diff both need it.
QList<DiffHunk> diffHunks(const QStringList& base, const QStringList& current, int maxDifferences);

/// 包含某一行（目前內容，0 起算）的差異；刪除標記所在的那一行也算。
/// The hunk covering a line of the current content (0-based), including the line a deletion marks.
std::optional<DiffHunk> hunkAtLine(const QList<DiffHunk>& hunks, int line);

/// 把 current 中的一段差異換回 base 的內容 / Replace one hunk of current with base's content.
QStringList revertHunk(const QStringList& base, const QStringList& current, const DiffHunk& hunk);

/// 並排差異的一列：左右各一行（沒有對應時為空），以及這列的種類。
/// One row of a side-by-side diff: a line on each side (empty when there is none) and the row's kind.
struct SideBySideRow {
    enum class Kind { Same, Changed, Removed, Added };
    QString left;
    QString right;
    int leftLine = -1;
    int rightLine = -1;
    Kind kind = Kind::Same;
};

/// 依差異對齊兩邊，短的一邊補空列，讓兩欄可以同步捲動。
/// Align both sides by their hunks, padding the shorter side, so two columns can scroll together.
QList<SideBySideRow> alignSideBySide(const QStringList& base, const QStringList& current, const QList<DiffHunk>& hunks);

/// `git blame --porcelain` 的一行結果 / One line of `git blame --porcelain`.
struct BlameLine {
    QString commit;
    QString author;
    qint64 authorTime = 0;
    QString summary;
    /// 還沒提交的修改（commit 全為 0）/ A change not committed yet (all-zero commit).
    bool uncommitted() const;
};

/// 解析 `git blame --porcelain`，依最終行號排列 / Parse `git blame --porcelain`, ordered by final line.
QList<BlameLine> parseBlamePorcelain(const QByteArray& output);

/// 一筆提交（檔案歷史用）/ One commit, for a file's history.
struct GitCommitInfo {
    QString hash;
    QString shortHash;
    QString author;
    QString date;
    QString subject;
};

/// 解析 `git log --format=%H%x00%h%x00%an%x00%ad%x00%s` 的輸出 / Parse that `git log` format.
QList<GitCommitInfo> parseGitLog(const QByteArray& output);

/// 一筆 stash：名稱（stash@{0}）與說明 / One stash: its name (stash@{0}) and description.
struct GitStash {
    QString name;
    QString description;
};

/// 解析 `git stash list --format=%gd%x00%s` / Parse `git stash list --format=%gd%x00%s`.
QList<GitStash> parseStashList(const QByteArray& output);

}  // namespace je
