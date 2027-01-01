#pragma once

#include "core/Checkpoints.h"
#include "core/GitWorktrees.h"

#include <array>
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

struct PairSummary {
    qsizetype both = 0;
    qsizetype same = 0;
    qsizetype unknown = 0;
    QStringList paths;
};

PairSummary summarizePair(const WorktreeComparison& comparison);

struct IntegrationSelection {
    qsizetype row;
    bool right;
    std::optional<OverlapSegment> segment;
};

enum class IntegrationStatus { Same, Missing, Different, Unknown };
enum class IntegrationDecision { Pending, Equivalent, Revise, Declined };

struct IntegrationItem {
    QString path;
    QString source;
    int baseStart = -1;
    int baseCount = 0;
    int targetStart = -1;
    int targetCount = 0;
    IntegrationStatus status = IntegrationStatus::Unknown;
    IntegrationDecision decision = IntegrationDecision::Pending;
    QString reason;
    bool changed = false;
    QByteArray sourceBlob, sourceMode, destinationBlob, destinationMode, oldPathBlob, oldPathMode;

    QString statusText() const;
    bool satisfied() const;
    bool operator==(const IntegrationItem&) const = default;
};

struct IntegrationReport {
    QString destination;
    QString tree;
    QList<IntegrationItem> items;
    std::array<GitWorktree, 3> roots;
    QString leftTree, rightTree, base;
    bool operator==(const IntegrationReport&) const = default;
};

struct IntegrationFreshness {
    bool left = false;
    bool right = false;
    bool destination = false;

    bool current() const { return left && right && destination; }
};

// 預覽資料隨對話框釋放，驗收只留下版本與判斷。
// Preview data lives only in the dialog. Acceptance keeps the versions and decisions.
struct IntegrationCheck {
    IntegrationReport report;
    std::array<WorktreeVersion, 3> versions;
    QList<std::array<TreeChange, 3>> files;
    QString error;
};

OverlapAnalysis classifyOverlap(const QString& base, const QString& left, const QString& right, int limit = 1024);

struct InterfaceIssue {
    bool definitionRight = false;
    QString definitionPath, callPath, name, reason;
    int definitionLine = 0, callLine = 0;
    bool uncertain = false;
};

struct Coordination {
    QString leftRoot, rightRoot, base, leftTree, rightTree;
    QStringList items;
    GitWorktree leftSource, rightSource;
    QList<WorktreePair> pairs;
    QList<InterfaceIssue> issues;
    std::optional<IntegrationReport> destination;
};

/// 僅在工作執行緒呼叫。兩邊的物件分開存放，讀檔時仍要使用各自的儲存區。
/// Workers only. Each snapshot has its own object directory, also needed when reading individual files.
WorktreeComparison compareWorktrees(const QString& first, const QString& second, const QString& checkpoints,
                                    const std::shared_ptr<std::atomic_bool>& cancelled);
WorktreeContent worktreeContent(const WorktreeVersion& version, const TreeChange& change);
QList<OverlapAnalysis> analyzeOverlaps(WorktreeComparison comparison, const std::shared_ptr<std::atomic_bool>& cancelled,
                                      bool includeIndependent = false);
bool coordinationCurrent(const Coordination& value, const QString& checkpointsFolder);
IntegrationCheck checkIntegration(const WorktreeComparison& comparison, const QList<IntegrationSelection>& selected,
                                  const QString& destination, const QString& checkpoints, const IntegrationReport& previous,
                                  const std::shared_ptr<std::atomic_bool>& cancelled);
IntegrationFreshness checkIntegrationVersions(const IntegrationReport& report, const QString& checkpointsFolder,
                                              const std::shared_ptr<std::atomic_bool>& cancelled = {});
bool integrationCurrent(const IntegrationReport& report, const QString& checkpointsFolder,
                        const std::shared_ptr<std::atomic_bool>& cancelled = {});

}  // namespace je
