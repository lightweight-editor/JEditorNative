#include "core/WorktreeComparison.h"

#include "core/LspTypes.h"
#include "core/Review.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>

namespace je {

namespace {

constexpr qint64 kMaxTextBytes = 1024 * 1024;

QString tr(const char* text) {
    return QCoreApplication::translate("WorktreeComparison", text);
}

GitWorktree findWorktree(const QList<GitWorktree>& trees, const QString& path) {
    const QString key = pathKey(path);
    for (const GitWorktree& tree : trees) {
        if (!tree.bare && !tree.missing && pathKey(tree.path) == key) {
            return tree;
        }
    }
    return {};
}

QList<GitWorktree> listWorktrees(const GitContext& git) {
    const GitOutput list = runGitWorker(git, worktreeListArguments());
    return list.ok ? parseWorktrees(list.data) : QList<GitWorktree>();
}

bool hasCommit(const GitWorktree& tree) {
    return !tree.head.isEmpty() && tree.head != QString(tree.head.size(), u'0');
}

QString commonAncestor(const GitContext& git, const GitWorktree& a, const GitWorktree& b, QString& error) {
    if (a.path.isEmpty() || b.path.isEmpty() || a.path == b.path) {
        error = tr("Select two available worktrees of the same repository.");
    } else if (!hasCommit(a) || !hasCommit(b)) {
        error = tr("Both worktrees need a commit before comparison.");
    } else {
        const GitOutput bases = runGitWorker(git, {"merge-base", "--all", a.head, b.head});
        const QByteArray base = bases.data.trimmed();
        if (!bases.ok || base.isEmpty()) {
            error = bases.error.isEmpty() ? tr("These worktrees have no common ancestor.") : bases.error;
        } else if (base.contains('\n')) {
            error = tr("These worktrees have more than one best common ancestor.");
        } else {
            return QString::fromLatin1(base);
        }
    }
    return {};
}

QList<qsizetype> uniqueMatchIndicesByPath(const QList<TreeChange>& from, const QList<TreeChange>& to) {
    QHash<QString, qsizetype> byPath;
    for (qsizetype i = 0; i < to.size(); ++i) {
        const auto& change = to.at(i);
        for (const QString& name : {change.path, change.oldPath}) {
            byPath.insert(name, byPath.value(name, i) == i ? i : -1);
        }
    }
    QList<qsizetype> indices;
    for (const auto& change : from) {
        const auto next = byPath.value(change.path, byPath.value(change.oldPath, -1));
        indices.append(byPath.value(change.oldPath, next) == next ? next : -1);
    }
    return indices;
}

QList<WorktreePair> pairChanges(const QList<TreeChange>& left, const QList<TreeChange>& right) {
    const auto forward = uniqueMatchIndicesByPath(left, right);
    const auto reverse = uniqueMatchIndicesByPath(right, left);
    QList<WorktreePair> rows;
    QSet<qsizetype> paired;
    for (qsizetype i = 0; i < left.size(); ++i) {
        const qsizetype other = forward.at(i);
        if (other >= 0 && reverse.at(other) == i) {
            rows.append(WorktreePair{left.at(i), right.at(other)});
            paired.insert(other);
        } else {
            rows.append(WorktreePair{left.at(i), {}});
        }
    }
    for (qsizetype i = 0; i < right.size(); ++i) {
        if (!paired.contains(i)) {
            rows.append(WorktreePair{{}, right.at(i)});
        }
    }
    return rows;
}

QList<TreeChange> changesSince(WorktreeVersion& version, const QString& checkpoints, WorktreeComparison& result,
                               const std::shared_ptr<std::atomic_bool>& cancelled) {
    GitContext git = checkpointContext(version.source.path);
    git.cancelled = cancelled;
    version.store = openCheckpointStore(git, checkpoints, &result.error);
    if (!version.store.isValid() || version.store.isPrivate || pathKey(version.store.git.root) != pathKey(git.root)) {
        if (result.error.isEmpty()) {
            result.error = tr("The worktree is no longer available. Refresh to try again.");
        }
        return {};
    }
    bool incomplete = false;
    const QString tree = snapshotTree(version.store, &result.error, &incomplete);
    result.incomplete |= incomplete;
    return tree.isEmpty() ? QList<TreeChange>() : compareTrees(version.store, result.base + "^{tree}", tree, &result.error);
}

}  // namespace

bool WorktreePair::sameResult() const {
    return left && right && left->path == right->path && left->newMode == right->newMode && left->newBlob == right->newBlob;
}

WorktreeComparison compareWorktrees(const QString& first, const QString& second, const QString& checkpoints,
                                    const std::shared_ptr<std::atomic_bool>& cancelled) {
    WorktreeComparison result;
    GitContext git = checkpointContext(first);
    git.cancelled = cancelled;
    git.environment.insert(QStringLiteral("GIT_OPTIONAL_LOCKS"), QStringLiteral("0"));
    const auto before = listWorktrees(git);
    result.left.source = findWorktree(before, first);
    result.right.source = findWorktree(before, second);
    result.base = commonAncestor(git, result.left.source, result.right.source, result.error);
    if (result.base.isEmpty() || checkpoints.isEmpty()) {
        if (result.error.isEmpty()) {
            result.error = tr("The checkpoint folder is not available.");
        }
        return result;
    }
    const auto left = changesSince(result.left, checkpoints, result, cancelled);
    if (!result.error.isEmpty()) {
        return result;
    }
    const auto right = changesSince(result.right, checkpoints, result, cancelled);
    if (!result.error.isEmpty()) {
        return result;
    }
    // 從另一邊重讀，也能發現它的資料夾被換成另一個倉庫。
    // Re-read from the other side to catch its directory being replaced by a different repository.
    git.root = second;
    const auto after = listWorktrees(git);
    if (findWorktree(after, first) != result.left.source || findWorktree(after, second) != result.right.source) {
        result.error = tr("A worktree changed during comparison. Refresh to try again.");
        return result;
    }
    result.captured = QDateTime::currentDateTime();
    result.rows = pairChanges(left, right);
    return result;
}

WorktreeContent worktreeContent(const WorktreeVersion& version, const TreeChange& change) {
    using Kind = WorktreeContent::Kind;
    if (change.kind == TreeChange::Kind::Deleted) {
        return {Kind::Deleted, {}};
    }
    if (change.isLink() || change.isSubmodule() || change.binary) {
        return {change.isLink() ? Kind::Link : change.isSubmodule() ? Kind::Submodule : Kind::Binary, {}};
    }
    const auto size = runGitWorker(version.store.git, {"cat-file", "-s", QString::fromLatin1(change.newBlob)});
    if (!size.ok) {
        return {};
    }
    if (size.data.trimmed().toLongLong() > kMaxTextBytes) {
        return {Kind::TooLarge, {}};
    }
    const auto blobs = readBlobs(version.store, {change.newBlob}, kMaxTextBytes);
    const auto data = blobs.constFind(change.newBlob);
    if (data == blobs.cend()) {
        return {};
    }
    if (data->contains('\0')) {
        return {Kind::Binary, {}};
    }
    return {data->isEmpty() ? Kind::Empty : Kind::Text, reviewText(*data)};
}

}  // namespace je
