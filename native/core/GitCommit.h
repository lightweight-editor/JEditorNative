#pragma once

#include "core/GitPatch.h"
#include "core/GitWorker.h"

namespace je {

struct GitSelection {
    QString path;
    QByteArray fingerprint;
    QSet<int> hunks;
    bool operator==(const GitSelection&) const = default;
};

struct GitCommitRequest {
    QString head;
    QString branch;
    QList<GitSelection> files;
    QString message;
    bool amend = false;
    bool signOff = false;
    bool stageOnly = false;
    bool operator==(const GitCommitRequest&) const = default;
};

struct GitCommitResult {
    bool ok = false;
    bool committed = false;
    QString output;
    QList<GitPatch> remaining;
    /// git 或倉庫的 hook 拒絕了這次提交，不是準備時出錯 / git or a hook of the repository refused the commit, rather than its preparation failing.
    bool rejected = false;
};

/// 由 GitRepository 的背景佇列呼叫。先使用獨立索引，再只套用使用者指定的變更。
/// Called on the repository's worker lane. Prepare a private index and apply only the chosen edits.
GitPatch readGitPatch(const GitContext& context, const QString& path, QString* error);
GitCommitResult applyGitSelection(const GitContext& context, const GitCommitRequest& request);

}  // namespace je
