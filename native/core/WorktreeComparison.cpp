#include "core/WorktreeComparison.h"

#include "core/GitParse.h"
#include "core/LspTypes.h"
#include "core/Review.h"

#include <QCoreApplication>
#include <QHash>
#include <QSet>

#include <algorithm>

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
        const auto next = byPath.value(change.path, byPath.value(change.oldPath, -2));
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
            rows.append(WorktreePair{left.at(i), {}, other != -2});
        }
    }
    for (qsizetype i = 0; i < right.size(); ++i) {
        if (!paired.contains(i)) {
            rows.append(WorktreePair{{}, right.at(i), reverse.at(i) != -2});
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
    version.tree = snapshotTree(version.store, &result.error, &incomplete);
    result.incomplete |= incomplete;
    return version.tree.isEmpty() ? QList<TreeChange>() : compareTrees(version.store, result.base + "^{tree}", version.tree, &result.error);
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

namespace {

// 保留行尾，末尾的換行不會多算成一行 / Keep terminators without counting a trailing newline as another line.
QStringList linesOf(const QString& text) {
    QStringList lines;
    for (qsizetype start = 0; start < text.size();) {
        const auto newline = text.indexOf(u'\n', start);
        const auto end = newline < 0 ? text.size() : newline + 1;
        lines.append(text.mid(start, end - start));
        start = end;
    }
    return lines;
}

struct Edit {
    int start;
    int end;
    int delta;
    bool left;
};

struct Region {
    int start;
    int end;
    bool left = false;
    bool right = false;
    int leftDelta = 0;
    int rightDelta = 0;
    bool adjacent = false;
};

// 同一起點時先看插入，才不會把邊界的間隙算進下一段。
// Sort insertions first at a shared start so a boundary gap stays outside the next edit.
QList<Region> regions(const QList<DiffHunk>& left, const QList<DiffHunk>& right) {
    QList<Edit> edits;
    for (const auto* side : {&left, &right}) {
        for (const auto& h : *side) {
            edits.append(Edit{h.baseStart, h.baseStart + h.baseCount, h.currentCount - h.baseCount, side == &left});
        }
    }
    std::sort(edits.begin(), edits.end(), [](const Edit& a, const Edit& b) {
        return a.start == b.start ? a.end < b.end : a.start < b.start;
    });
    QList<Region> result;
    for (const auto& edit : std::as_const(edits)) {
        const bool touches = !result.isEmpty() && result.last().end == edit.start;
        const bool sameGap = touches && edit.start == edit.end && result.last().start == edit.start;
        if (result.isEmpty() || (edit.start >= result.last().end && !sameGap)) {
            if (touches) {
                result.last().adjacent = true;
            }
            result.append(Region{edit.start, edit.end});
            result.last().adjacent = touches;
        }
        auto& group = result.last();
        group.end = std::max(group.end, edit.end);
        (edit.left ? group.left : group.right) = true;
        (edit.left ? group.leftDelta : group.rightDelta) += edit.delta;
    }
    return result;
}

OverlapRange slice(const QStringList& lines, int start, int count) {
    QString text;
    for (int i = start; i < start + count; ++i) {
        text += lines.at(i);
    }
    return {start, count, text};
}

OverlapAnalysis analyzePair(const WorktreeComparison& comparison, const WorktreePair& pair) {
    using Kind = WorktreeContent::Kind;
    if (pair.ambiguous) {
        return {{}, tr("Ambiguous path pairing")};
    }
    if (!pair.left || !pair.right || pair.sameResult()) {
        return {};
    }
    const auto& a = *pair.left;
    const auto& b = *pair.right;
    if (a.oldPath != b.oldPath || a.oldBlob.isEmpty() || a.oldBlob != b.oldBlob) {
        return {{}, tr("No unique ancestor file")};
    }
    TreeChange ancestor = a;
    ancestor.kind = TreeChange::Kind::Modified;
    ancestor.newBlob = a.oldBlob;
    const auto base = worktreeContent(comparison.left, ancestor);
    const auto left = worktreeContent(comparison.left, a);
    const auto right = worktreeContent(comparison.right, b);
    for (auto kind : {base.kind, left.kind, right.kind}) {
        switch (kind) {
        case Kind::Binary: return {{}, tr("Binary file")};
        case Kind::Link: return {{}, tr("Symbolic link")};
        case Kind::Submodule: return {{}, tr("Submodule")};
        case Kind::TooLarge: return {{}, tr("Too large to preview")};
        case Kind::Unavailable: return {{}, tr("Snapshot unavailable. Refresh to try again.")};
        default: break;
        }
    }
    if ((a.newBlob != b.newBlob && left.text == right.text) ||
        left.text.contains(QChar::ReplacementCharacter) || right.text.contains(QChar::ReplacementCharacter) ||
        base.text.contains(QChar::ReplacementCharacter)) {
        return {{}, tr("Text could not be compared exactly")};
    }
    return classifyOverlap(base.text, left.text, right.text);
}

}  // namespace

OverlapAnalysis classifyOverlap(const QString& base, const QString& left, const QString& right, int limit) {
    using Kind = OverlapSegment::Kind;
    constexpr int kMaxLines = 50000;
    if (limit <= 0 || base.count(u'\n') > kMaxLines || left.count(u'\n') > kMaxLines || right.count(u'\n') > kMaxLines) {
        return {{}, tr("Diff limit reached")};
    }
    const auto original = linesOf(base);
    const auto a = linesOf(left);
    const auto b = linesOf(right);
    const auto x = diffHunks(original, a, limit);
    const auto y = diffHunks(original, b, limit);
    if ((x.isEmpty() && base != left) || (y.isEmpty() && base != right)) {
        return {{}, tr("Diff limit reached")};
    }
    OverlapAnalysis result;
    int leftOffset = 0, rightOffset = 0;
    for (const Region& group : regions(x, y)) {
        const int length = group.end - group.start;
        OverlapSegment segment;
        segment.base = slice(original, group.start, length);
        segment.left = slice(a, group.start + leftOffset, length + group.leftDelta);
        segment.right = slice(b, group.start + rightOffset, length + group.rightDelta);
        if (group.left && group.right) {
            segment.kind = segment.left.text == segment.right.text ? Kind::Same : Kind::Overlap;
        } else if (group.adjacent) {
            segment.kind = Kind::Adjacent;
        }
        result.segments.append(std::move(segment));
        leftOffset += group.leftDelta;
        rightOffset += group.rightDelta;
    }
    return result;
}

QList<OverlapAnalysis> analyzeOverlaps(WorktreeComparison comparison, const std::shared_ptr<std::atomic_bool>& cancelled) {
    comparison.left.store.git.cancelled = cancelled;
    comparison.right.store.git.cancelled = cancelled;
    constexpr qsizetype kMaxSegments = 4096;
    constexpr qsizetype kMaxCharacters = 4 * 1024 * 1024;
    qsizetype segments = 0, characters = 0;
    QList<OverlapAnalysis> results;
    for (const auto& pair : std::as_const(comparison.rows)) {
        if (cancelled && cancelled->load()) {
            return {};
        }
        auto result = analyzePair(comparison, pair);
        qsizetype size = 0;
        for (const auto& segment : std::as_const(result.segments)) {
            size += segment.base.text.size() + segment.left.text.size() + segment.right.text.size();
        }
        if (segments + result.segments.size() > kMaxSegments || characters + size > kMaxCharacters) {
            result = {{}, tr("Analysis size limit reached")};
        } else {
            segments += result.segments.size();
            characters += size;
        }
        results.append(std::move(result));
    }
    return results;
}

bool coordinationCurrent(const Coordination& value, const QString& checkpointsFolder) {
    if (value.items.isEmpty() || value.pairs.isEmpty() || value.base.isEmpty() || value.leftTree.isEmpty() ||
        value.rightTree.isEmpty() || value.leftRoot.isEmpty() || value.rightRoot.isEmpty()) {
        return false;
    }
    const auto now = compareWorktrees(value.leftRoot, value.rightRoot, checkpointsFolder, {});
    if (!now.error.isEmpty() || now.incomplete || now.base != value.base || now.left.source != value.leftSource ||
        now.right.source != value.rightSource || now.left.tree != value.leftTree || now.right.tree != value.rightTree) {
        return false;
    }
    for (const auto& pair : value.pairs) {
        if (!pair.left || !pair.right || pair.ambiguous || !now.rows.contains(pair)) {
            return false;
        }
    }
    return true;
}

}  // namespace je
