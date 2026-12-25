#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// `git worktree list --porcelain` 的一個工作樹；第一個是主要的那個
/// One worktree of `git worktree list --porcelain`; the first is the main one.
struct GitWorktree {
    QString path;
    QString head;
    QString branch;  ///< 分離 HEAD 或裸倉庫時為空 / Empty on a detached HEAD or in a bare repository.
    bool main = false;
    bool bare = false;
    bool locked = false;
    QString lockReason;
    /// 資料夾已經不在，只剩紀錄 / The folder is gone and only the record is left.
    bool missing = false;

    bool operator==(const GitWorktree&) const = default;
};

QStringList worktreeListArguments();
QList<GitWorktree> parseWorktrees(const QByteArray& output);

struct NewWorktree {
    QString path;
    QString branch;
    /// 不是空的時從這裡建立 branch；空的時簽出既有的 branch
    /// When set, branch is created from here; when empty, the existing branch is checked out.
    QString start;
};
/// 輸入不合法時回傳空清單 / Invalid input gives an empty list.
QStringList addWorktreeArguments(const NewWorktree& worktree);
/// 資料夾不見的只清掉紀錄；force 會連未提交的修改一起刪除
/// A missing folder only has its record cleared; force deletes uncommitted changes too.
QStringList removeWorktreeArguments(const GitWorktree& worktree, bool force);
/// 預設放在主要工作樹旁邊：repo 與 feature/x 得到 repo-feature-x
/// Next to the main worktree by default: repo and feature/x give repo-feature-x.
QString suggestedWorktreePath(const QString& mainPath, const QString& branch);

enum class SubmoduleState { Current, Moved, NotCloned, Conflicted };

/// `git submodule status` 的一個 submodule / One submodule of `git submodule status`.
struct GitSubmodule {
    QString path;
    QString commit;
    QString description;
    SubmoduleState state = SubmoduleState::Current;
    /// 裡面有沒提交的修改 / It has uncommitted changes inside.
    bool changed = false;
};

QStringList submoduleListArguments();
QList<GitSubmodule> parseSubmodules(const QByteArray& output);
/// 簽出記錄的提交，沒有的先複製；paths 空白表示全部 / Check out the recorded commits, cloning what is missing; empty paths
/// means all of them.
QStringList updateSubmodulesArguments(const QStringList& paths);

}  // namespace je
