#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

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

}  // namespace je
