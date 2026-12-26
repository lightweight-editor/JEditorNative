#pragma once

#include "core/Checkpoints.h"
#include "core/GitWorktrees.h"

#include <optional>

namespace je {

struct WorktreePair {
    std::optional<TreeChange> left;
    std::optional<TreeChange> right;

    bool sameResult() const;
};

struct WorktreeVersion {
    GitWorktree source;
    CheckpointStore store;
};

struct WorktreeComparison {
    WorktreeVersion left;
    WorktreeVersion right;
    QString base;
    QDateTime captured;
    QList<WorktreePair> rows;
    bool incomplete = false;
    QString error;
};

struct WorktreeContent {
    enum class Kind { Text, Empty, Deleted, Binary, Link, Submodule, TooLarge, Unavailable };
    Kind kind = Kind::Unavailable;
    QString text;
};

/// 僅在工作執行緒呼叫。兩邊的物件分開存放，讀檔時仍要使用各自的儲存區。
/// Workers only. Each snapshot has its own object directory, also needed when reading individual files.
WorktreeComparison compareWorktrees(const QString& first, const QString& second, const QString& checkpoints,
                                    const std::shared_ptr<std::atomic_bool>& cancelled);
WorktreeContent worktreeContent(const WorktreeVersion& version, const TreeChange& change);

}  // namespace je
