#pragma once

#include "core/GitWorker.h"
#include "core/GitWorktrees.h"
#include "core/MergeRequests.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

// 這裡的函式都會執行程式或走過整個資料夾，只能在工作執行緒呼叫 / Everything here runs programs or walks whole folders: workers only.

/// 使用者登入過的 gh 或 glab；遠端看不出是哪一家、或沒有安裝時沒有
/// The user's signed-in gh or glab. None when the remote does not tell the service or its client is not installed.
struct RequestClient {
    Forge forge = Forge::GitHub;
    QStringList command;
};
std::optional<RequestClient> findRequestClient(const GitContext& git);
/// 這個分支最值得看的 PR 或 MR：開著的優先，再來是合併的。別人分叉裡同名的分支不算。
/// The pull or merge request of a branch that matters most: an open one, then a merged one. A branch of the same name in somebody's fork does not
/// count.
std::optional<BranchRequest> readBranchRequest(const RequestClient& client, const GitContext& git, const QString& branch);

/// 一個工作樹能不能收掉 / Whether a worktree can be cleaned up.
struct WorktreeVerdict {
    enum class State { Finished, InUse, Locked, Detached, Changed, Untouched, MoreCommits, NotMerged, Unreadable };

    State state = State::Unreadable;
    /// 工作已經在這個分支裡；由 PR 合併的是空的 / The branch that has the work already; empty when a pull request was merged.
    QString base;
    /// 只在做完時才量 / Measured only for a finished one.
    qint64 bytes = 0;
    /// Git 忽略、只有這裡有、又不像能重新產生的；資料夾以 / 結尾 / What Git ignores, exists only here and does not look like something that can be
    /// made again. A folder ends in '/'.
    QStringList onlyHere;
    QByteArray ignoredSnapshot;
    QString error;

    bool operator==(const WorktreeVerdict&) const = default;
};
QStringList activeWorktreeFolders(const QString& open);
/// git.root 是這個工作樹；inUse 是有人在用的資料夾 / git.root is this worktree, and inUse are folders that somebody uses.
WorktreeVerdict judgeWorktree(const GitContext& git, const GitWorktree& worktree, const QString& mainPath, const std::optional<BranchRequest>& request, const QStringList& inUse);

/// 移除工作樹；失敗時回傳原因。Windows 上的 git 會順著資料夾連結（junction）刪掉外面的檔案，所以先拆掉連結。
/// Removes a worktree and returns why it failed, if it did. Git on Windows follows a folder link (junction) and deletes the files outside, so the
/// links are taken out first.
/// 批次清理提供當時勾選的結果，再查使用中的代理與被忽略的檔案。
/// Batch cleanup supplies the reviewed verdict to recheck active agents and ignored files.
QString removeWorktree(const GitContext& git, const GitWorktree& worktree, bool force, const WorktreeVerdict* reviewed = nullptr);
/// 分支還停在 commit 時才刪除 / Deletes the branch only while it is still at commit.
QString deleteFinishedBranch(const GitContext& git, const QString& branch, const QString& commit);

}  // namespace je
