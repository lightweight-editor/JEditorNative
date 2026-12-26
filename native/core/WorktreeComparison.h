#pragma once

#include "core/Checkpoints.h"
#include "core/GitWorktrees.h"

#include <optional>

namespace je {

struct WorktreePair {
    std::optional<TreeChange> left;
    std::optional<TreeChange> right;
    bool ambiguous = false;

    bool sameResult() const;
    bool operator==(const WorktreePair&) const = default;
};

struct WorktreeVersion {
    GitWorktree source;
    CheckpointStore store;
    QString tree;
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

struct OverlapRange {
    int start = 0;
    int count = 0;
    QString text;
};

struct OverlapSegment {
    enum class Kind { Separate, Adjacent, Overlap, Same };
    Kind kind = Kind::Separate;
    OverlapRange base;
    OverlapRange left;
    OverlapRange right;
};

struct OverlapAnalysis {
    QList<OverlapSegment> segments;
    QString reason;
};

OverlapAnalysis classifyOverlap(const QString& base, const QString& left, const QString& right, int limit = 1024);

struct Coordination {
    QString leftRoot, rightRoot, base, leftTree, rightTree;
    QStringList items;
    GitWorktree leftSource, rightSource;
    QList<WorktreePair> pairs;
};

/// 僅在工作執行緒呼叫。兩邊的物件分開存放，讀檔時仍要使用各自的儲存區。
/// Workers only. Each snapshot has its own object directory, also needed when reading individual files.
WorktreeComparison compareWorktrees(const QString& first, const QString& second, const QString& checkpoints,
                                    const std::shared_ptr<std::atomic_bool>& cancelled);
WorktreeContent worktreeContent(const WorktreeVersion& version, const TreeChange& change);
QList<OverlapAnalysis> analyzeOverlaps(WorktreeComparison comparison, const std::shared_ptr<std::atomic_bool>& cancelled);
bool coordinationCurrent(const Coordination& value, const QString& checkpointsFolder);

}  // namespace je
