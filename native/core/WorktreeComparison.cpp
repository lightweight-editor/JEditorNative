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

bool captureVersion(WorktreeVersion& version, const QString& checkpoints, QString& error, bool& incomplete,
                    const std::shared_ptr<std::atomic_bool>& cancelled) {
    GitContext git = checkpointContext(version.source.path);
    git.cancelled = cancelled;
    version.store = openCheckpointStore(git, checkpoints, &error);
    if (!version.store.isValid() || version.store.isPrivate || pathKey(version.store.git.root) != pathKey(git.root)) {
        if (error.isEmpty()) {
            error = tr("The worktree is no longer available. Refresh to try again.");
        }
        return false;
    }
    bool skipped = false;
    version.tree = snapshotTree(version.store, &error, &skipped);
    incomplete |= skipped;
    return !version.tree.isEmpty();
}

QList<TreeChange> changesSince(WorktreeVersion& version, const QString& checkpoints, WorktreeComparison& result,
                               const std::shared_ptr<std::atomic_bool>& cancelled) {
    if (!captureVersion(version, checkpoints, result.error, result.incomplete, cancelled)) {
        return {};
    }
    return compareTrees(version.store, result.base + "^{tree}", version.tree, &result.error);
}

}  // namespace

bool WorktreePair::sameResult() const {
    return left && right && left->path == right->path && left->newMode == right->newMode && left->newBlob == right->newBlob;
}

PairSummary summarizePair(const WorktreeComparison& comparison) {
    PairSummary result;
    for (const auto& row : comparison.rows) {
        if (!row.ambiguous && (!row.left || !row.right)) {
            continue;
        }
        result.both += row.left && row.right;
        result.same += row.sameResult();
        result.unknown += row.ambiguous;
        for (const auto* change : {&row.left, &row.right}) {
            if (*change) {
                result.paths << (*change)->path << (*change)->oldPath;
            }
        }
    }
    result.paths.removeDuplicates();
    return result;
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

namespace {

constexpr qsizetype kPreviewFiles = 8;

struct TextBatch {
    using Kind = WorktreeContent::Kind;
    QList<QByteArray> pending;
    QHash<QByteArray, QByteArray> blobs;
    QSet<QByteArray> oversized;

    void add(const TreeChange& file) {
        if (file.kind != TreeChange::Kind::Deleted && !file.binary && !file.isLink() && !file.isSubmodule()) {
            pending.append(file.newBlob);
        }
    }

    void read(const WorktreeVersion& version) {
        blobs = readBlobs(version.store, pending, kMaxTextBytes, &oversized);
        pending.clear();
    }

    WorktreeContent get(const TreeChange& file) const {
        if (file.kind == TreeChange::Kind::Deleted) return {Kind::Deleted, {}};
        if (file.isLink()) return {Kind::Link, {}};
        if (file.isSubmodule()) return {Kind::Submodule, {}};
        if (file.binary) return {Kind::Binary, {}};
        if (oversized.contains(file.newBlob)) return {Kind::TooLarge, {}};
        const auto data = blobs.constFind(file.newBlob);
        if (data == blobs.cend()) return {};
        if (data->contains('\0')) return {Kind::Binary, {}};
        return {data->isEmpty() ? Kind::Empty : Kind::Text, reviewText(*data)};
    }
};

}  // namespace

WorktreeContent worktreeContent(const WorktreeVersion& version, const TreeChange& change) {
    TextBatch contents;
    contents.add(change);
    contents.read(version);
    return contents.get(change);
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

TreeChange ancestorOf(const TreeChange& change) {
    TreeChange file;
    file.newBlob = change.oldBlob;
    file.newMode = change.oldMode;
    file.binary = change.binary;
    return file;
}

using OverlapBatch = std::array<TextBatch, 2>;

bool independent(const WorktreePair& pair) {
    return !pair.left || !pair.right || pair.sameResult();
}

OverlapBatch overlapBatch(const WorktreeComparison& comparison, qsizetype first, bool includeIndependent) {
    OverlapBatch batch;
    const auto end = qMin(first + kPreviewFiles, comparison.rows.size());
    for (auto i = first; i < end; ++i) {
        const auto& pair = comparison.rows.at(i);
        if (pair.ambiguous || (!includeIndependent && independent(pair)) || (!pair.left && !pair.right)) continue;
        const auto& source = pair.left ? *pair.left : *pair.right;
        if (source.oldBlob.isEmpty()) continue;
        batch.front().add(ancestorOf(source));
        if (pair.left) batch.front().add(*pair.left);
        if (pair.right) batch.back().add(*pair.right);
    }
    batch.front().read(comparison.left);
    batch.back().read(comparison.right);
    return batch;
}

OverlapAnalysis analyzePair(const OverlapBatch& batch, const WorktreePair& pair, bool includeIndependent) {
    using Kind = WorktreeContent::Kind;
    if (pair.ambiguous || (!pair.left && !pair.right)) {
        return {{}, tr("Ambiguous path pairing")};
    }
    if (!includeIndependent && independent(pair)) {
        return {};
    }
    const auto& a = pair.left ? *pair.left : *pair.right;
    const auto& b = pair.right ? *pair.right : *pair.left;
    if (a.oldBlob.isEmpty() && independent(pair)) {
        return {};
    }
    if (a.oldPath != b.oldPath || a.oldBlob.isEmpty() || a.oldBlob != b.oldBlob) {
        return {{}, tr("No unique ancestor file")};
    }
    const auto base = batch.front().get(ancestorOf(a));
    const auto left = pair.left ? batch.front().get(a) : base;
    const auto right = pair.right ? batch.back().get(b) : base;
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

QList<OverlapAnalysis> analyzeOverlaps(WorktreeComparison comparison, const std::shared_ptr<std::atomic_bool>& cancelled, bool includeIndependent) {
    comparison.left.store.git.cancelled = cancelled;
    comparison.right.store.git.cancelled = cancelled;
    constexpr qsizetype kMaxSegments = 4096;
    constexpr qsizetype kMaxCharacters = 4 * 1024 * 1024;
    qsizetype segments = 0, characters = 0;
    QList<OverlapAnalysis> results;
    for (qsizetype first = 0; first < comparison.rows.size(); first += kPreviewFiles) {
        if (cancelled && cancelled->load()) return {};
        const auto batch = overlapBatch(comparison, first, includeIndependent);
        const auto end = qMin(first + kPreviewFiles, comparison.rows.size());
        for (auto i = first; i < end; ++i) {
            if (cancelled && cancelled->load()) return {};
            auto result = analyzePair(batch, comparison.rows.at(i), includeIndependent);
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
    }
    return results;
}

bool coordinationCurrent(const Coordination& value, const QString& checkpointsFolder) {
    if (value.items.isEmpty() || (value.pairs.isEmpty() && value.issues.isEmpty()) || value.base.isEmpty() || value.leftTree.isEmpty() ||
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
    const auto changed = [&now](bool right, const QString& path) {
        return std::any_of(now.rows.cbegin(), now.rows.cend(), [&](const WorktreePair& pair) {
            const auto& file = right ? pair.right : pair.left;
            return !pair.ambiguous && file && file->path == path;
        });
    };
    for (const auto& issue : value.issues) {
        if (!changed(issue.definitionRight, issue.definitionPath) || !changed(!issue.definitionRight, issue.callPath)) {
            return false;
        }
    }
    return !value.destination || (value.destination->leftTree == value.leftTree && value.destination->rightTree == value.rightTree
        && value.destination->roots.front() == value.leftSource && value.destination->roots.at(1) == value.rightSource
        && integrationCurrent(*value.destination, checkpointsFolder));
}


QString IntegrationItem::statusText() const {
    switch (status) {
    case IntegrationStatus::Same: return tr("Same content and mode");
    case IntegrationStatus::Missing: return tr("Missing");
    case IntegrationStatus::Different: return tr("Different");
    case IntegrationStatus::Unknown: return tr("Unknown");
    }
    return {};
}

bool IntegrationItem::satisfied() const {
    if (status == IntegrationStatus::Unknown || decision == IntegrationDecision::Revise || decision == IntegrationDecision::Declined) {
        return false;
    }
    return status == IntegrationStatus::Same || (status == IntegrationStatus::Different
        && decision == IntegrationDecision::Equivalent && !reason.trimmed().isEmpty());
}

namespace {

using Token = std::shared_ptr<std::atomic_bool>;
using Status = IntegrationStatus;
using Entries = QHash<QString, TreeChange>;

bool snapshotIntegration(IntegrationCheck& result, const QString& left, const QString& right, const QString& destination,
                         const QString& checkpoints, const Token& cancelled) {
    auto& report = result.report;
    if (checkpoints.isEmpty() || destination.isEmpty() || pathKey(destination) == pathKey(left) || pathKey(destination) == pathKey(right)) {
        return false;
    }
    auto git = checkpointContext(destination);
    git.cancelled = cancelled;
    git.environment.insert(QStringLiteral("GIT_OPTIONAL_LOCKS"), QStringLiteral("0"));
    const auto roots = listWorktrees(git);
    report.roots = {findWorktree(roots, left), findWorktree(roots, right), findWorktree(roots, destination)};
    bool incomplete = false;
    for (size_t i = 0; i < report.roots.size(); ++i) {
        auto& version = result.versions.at(i);
        version.source = report.roots.at(i);
        if (version.source.path.isEmpty() || !captureVersion(version, checkpoints, result.error, incomplete, cancelled)) {
            return false;
        }
        const auto after = listWorktrees(version.store.git);
        for (const auto& root : report.roots) {
            if (findWorktree(after, root.path) != root) {
                return false;
            }
        }
    }
    if (incomplete) {
        result.error = tr("Incomplete comparison. Some new files were skipped.");
        return false;
    }
    report.destination = report.roots.back().path;
    report.tree = result.versions.back().tree;
    report.leftTree = result.versions.front().tree;
    report.rightTree = result.versions.at(1).tree;
    return true;
}

bool readEntries(const WorktreeVersion& version, const QSet<QString>& paths, Entries& entries) {
    const auto list = runGitWorker(version.store.git, {"ls-tree", "-z", "-r", "-t", "--full-tree", version.tree});
    if (!list.ok) {
        return false;
    }
    QByteArray objects;
    for (const auto& line : list.data.split('\0')) {
        if (line.isEmpty()) {
            continue;
        }
        const auto tab = line.indexOf('\t');
        const QString path = QString::fromUtf8(line.mid(tab + 1));
        if (!paths.contains(path)) {
            continue;
        }
        const auto fields = line.left(tab).split(' ');
        if (tab < 0 || fields.size() != 3 || entries.contains(path) || path.contains(QChar::ReplacementCharacter)) {
            return false;
        }
        TreeChange file;
        file.path = path;
        file.newMode = fields.first();
        file.newBlob = fields.last();
        entries.insert(path, file);
        if (fields.at(1) == "blob") {
            objects += file.newBlob + '\n';
        }
    }
    if (objects.isEmpty()) {
        return true;
    }
    // 物件可能已清理。只讀樹裡的代號無法證實內容仍存在。
    // A tree can outlive its blobs. Check that the selected objects still exist in this store.
    const auto check = runGitWorker(version.store.git, {"cat-file", "--batch-check=%(objectname)"}, objects);
    return check.ok && check.data == objects;
}

TreeChange entry(const Entries& entries, const QString& path) {
    auto file = entries.value(path);
    if (file.path.isEmpty()) {
        file.path = path;
        file.kind = TreeChange::Kind::Deleted;
    }
    return file;
}

struct SegmentFile {
    QByteArray baseBlob, targetBlob;
    QStringList base, target;
    QList<DiffHunk> edits;
    bool valid = false;
};

struct SegmentBatch {
    std::array<TextBatch, 3> texts;
    std::array<SegmentFile, 2> files;
    qsizetype end = 0;
};

SegmentBatch segmentBatch(const WorktreeComparison& comparison, const QList<IntegrationSelection>& selected, qsizetype start,
                          const IntegrationCheck& check, const Entries& destination) {
    SegmentBatch batch;
    QSet<qsizetype> rows;
    for (batch.end = start; batch.end < selected.size(); ++batch.end) {
        const auto& selection = selected.at(batch.end);
        if (!selection.segment) continue;
        const auto& pair = comparison.rows.at(selection.row);
        const auto& change = *(selection.right ? pair.right : pair.left);
        const auto target = entry(destination, change.path);
        if (target.newBlob.isEmpty() || target.newBlob == change.newBlob || target.newMode != change.newMode) continue;
        if (!rows.contains(selection.row) && rows.size() == kPreviewFiles) break;
        rows.insert(selection.row);
        batch.texts.at(selection.right ? 1 : 0).add(ancestorOf(change));
        batch.texts.back().add(target);
    }
    for (size_t side = 0; side < batch.texts.size(); ++side) {
        batch.texts.at(side).read(check.versions.at(side));
    }
    return batch;
}

SegmentFile segmentFile(const TextBatch& source, const TreeChange& change, const TextBatch& destination, const TreeChange& target) {
    const auto base = source.get(ancestorOf(change));
    const auto current = destination.get(target);
    constexpr int kMaxLines = 50000;
    using Kind = WorktreeContent::Kind;
    for (const auto* content : {&base, &current}) {
        if ((content->kind != Kind::Text && content->kind != Kind::Empty) || content->text.contains(QChar::ReplacementCharacter)
            || content->text.count(u'\n') > kMaxLines) {
            return {};
        }
    }
    SegmentFile file;
    file.baseBlob = change.oldBlob;
    file.targetBlob = target.newBlob;
    file.base = linesOf(base.text);
    file.target = linesOf(current.text);
    constexpr int kDiffLimit = 1024;
    file.edits = diffHunks(file.base, file.target, kDiffLimit);
    file.valid = !file.edits.isEmpty() || base.text == current.text;
    return file;
}

bool repeated(const QStringList& lines, const QString& text) {
    if (text.isEmpty()) {
        return false;
    }
    const auto needle = linesOf(text);
    const auto first = std::search(lines.cbegin(), lines.cend(), needle.cbegin(), needle.cend());
    return first != lines.cend() && std::search(first + 1, lines.cend(), needle.cbegin(), needle.cend()) != lines.cend();
}

// 只比對祖先中相同的位置，避免把別處出現的文字當成這一段。
// Map the selected ancestor interval through the destination edits. Text elsewhere cannot satisfy it.
Status segmentStatus(const SegmentFile& file, const OverlapRange& base, const OverlapRange& source, IntegrationItem& item) {
    if (!file.valid || repeated(file.target, source.text) || (!source.count && repeated(file.base, base.text))) {
        return Status::Unknown;
    }
    int start = base.start;
    int length = base.count;
    const int end = base.start + base.count;
    for (const auto& edit : file.edits) {
        const int last = edit.baseStart + edit.baseCount;
        const int delta = edit.currentCount - edit.baseCount;
        const bool sameGap = !base.count && !edit.baseCount && edit.baseStart == base.start;
        if (!sameGap && last <= base.start) {
            start += delta;
        } else if (!sameGap && edit.baseStart >= end) {
            break;
        } else if (edit.baseStart < base.start || last > end) {
            return Status::Different;
        } else {
            length += delta;
        }
    }
    if (start < 0 || length < 0 || start + length > file.target.size()) {
        return Status::Unknown;
    }
    item.targetStart = start;
    item.targetCount = length;
    const auto actual = slice(file.target, start, length);
    if (actual.text == source.text) {
        return Status::Same;
    }
    return actual.text == base.text || !actual.count ? Status::Missing : Status::Different;
}

Status assess(SegmentBatch& batch, const IntegrationSelection& selection, const TreeChange& change,
              const std::array<TreeChange, 3>& files, IntegrationItem& item) {
    const auto& source = files.at(selection.right ? 1 : 0);
    const auto& target = files.back();
    if (change.newBlob != source.newBlob || (!source.newBlob.isEmpty() && change.newMode != source.newMode)
        || change.isSubmodule() || target.isSubmodule()) {
        return Status::Unknown;
    }
    if (change.kind == TreeChange::Kind::Deleted) {
        return target.newBlob.isEmpty() ? Status::Same : Status::Different;
    }
    if (target.newBlob.isEmpty()) {
        return Status::Missing;
    }
    if (!item.oldPathBlob.isEmpty() || target.newMode != change.newMode) {
        return Status::Different;
    }
    if (target.newBlob == change.newBlob) {
        if (selection.segment) {
            const auto& part = selection.right ? selection.segment->right : selection.segment->left;
            item.targetStart = part.start;
            item.targetCount = part.count;
        }
        return Status::Same;
    }
    if (!selection.segment) {
        return Status::Different;
    }
    const auto side = selection.right ? 1 : 0;
    auto& cache = batch.files.at(side);
    if (cache.baseBlob != change.oldBlob || cache.targetBlob != target.newBlob) {
        cache = segmentFile(batch.texts.at(side), change, batch.texts.back(), target);
    }
    const auto& segment = *selection.segment;
    return segmentStatus(cache, segment.base, selection.right ? segment.right : segment.left, item);
}

void restoreDecision(IntegrationItem& item, const IntegrationItem& previous) {
    item.changed = item.path != previous.path || item.source != previous.source || item.baseStart != previous.baseStart
        || item.baseCount != previous.baseCount || item.targetStart != previous.targetStart || item.targetCount != previous.targetCount
        || item.status != previous.status || item.sourceBlob != previous.sourceBlob
        || item.sourceMode != previous.sourceMode || item.destinationBlob != previous.destinationBlob
        || item.destinationMode != previous.destinationMode || item.oldPathBlob != previous.oldPathBlob || item.oldPathMode != previous.oldPathMode;
    if (!item.changed && item.status != Status::Unknown) {
        item.decision = previous.decision;
        item.reason = previous.reason;
    }
}

void assessSelection(IntegrationCheck& check, const IntegrationSelection& selection, const WorktreePair& pair,
                     const std::array<Entries, 3>& entries, SegmentBatch& batch, const IntegrationReport& previous) {
    const size_t side = selection.right ? 1 : 0;
    const auto& change = *(selection.right ? pair.right : pair.left);
    const auto a = entry(entries.front(), pair.left ? pair.left->path : change.oldPath);
    const auto b = entry(entries.at(1), pair.right ? pair.right->path : change.oldPath);
    const auto target = entry(entries.back(), change.path);
    const std::array<TreeChange, 3> files{a, b, target};
    IntegrationItem item;
    item.source = check.report.roots.at(side).path;
    item.path = change.path;
    item.sourceBlob = files.at(side).newBlob;
    item.sourceMode = files.at(side).newMode;
    item.destinationBlob = target.newBlob;
    item.destinationMode = target.newMode;
    if (change.oldPath != change.path) {
        const auto old = entry(entries.back(), change.oldPath);
        item.oldPathBlob = old.newBlob;
        item.oldPathMode = old.newMode;
    }
    if (selection.segment) {
        item.baseStart = selection.segment->base.start;
        item.baseCount = selection.segment->base.count;
    }
    const bool recreated = change.oldPath != change.path && entries.at(side).contains(change.oldPath);
    item.status = pair.ambiguous || recreated ? Status::Unknown : assess(batch, selection, change, files, item);
    const auto index = check.report.items.size();
    if (previous.destination == check.report.destination && index < previous.items.size()) {
        if (previous.base != check.report.base || previous.roots != check.report.roots) {
            item.changed = true;
        } else {
            restoreDecision(item, previous.items.at(index));
        }
    }
    check.report.items.append(item);
    check.files.append(files);
}

}  // namespace

IntegrationCheck checkIntegration(const WorktreeComparison& comparison, const QList<IntegrationSelection>& selected,
                                  const QString& destination, const QString& checkpoints, const IntegrationReport& previous,
                                  const std::shared_ptr<std::atomic_bool>& cancelled) {
    IntegrationCheck result;
    result.error = tr("The worktree is no longer available. Refresh to try again.");
    if (comparison.incomplete || !comparison.error.isEmpty() || selected.isEmpty()) {
        return result;
    }
    QSet<QString> paths;
    for (const auto& selection : selected) {
        const auto pair = comparison.rows.value(selection.row);
        if (!(selection.right ? pair.right : pair.left)) {
            return result;
        }
        for (const auto* file : {&pair.left, &pair.right}) {
            if (*file) {
                paths.insert((*file)->oldPath);
                paths.insert((*file)->path);
            }
        }
    }
    if (!snapshotIntegration(result, comparison.left.source.path, comparison.right.source.path, destination, checkpoints, cancelled)) {
        return result;
    }
    result.report.base = comparison.base;
    std::array<Entries, 3> entries;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (!readEntries(result.versions.at(i), paths, entries.at(i))) {
            result.error = tr("Snapshot unavailable. Refresh to try again.");
            return result;
        }
    }
    for (qsizetype i = 0; i < selected.size();) {
        if (cancelled && cancelled->load()) return {};
        auto batch = segmentBatch(comparison, selected, i, result, entries.back());
        for (; i < batch.end; ++i) {
            if (cancelled && cancelled->load()) return {};
            const auto& selection = selected.at(i);
            assessSelection(result, selection, comparison.rows.at(selection.row), entries, batch, previous);
        }
    }
    result.error.clear();
    return result;
}

IntegrationFreshness checkIntegrationVersions(const IntegrationReport& report, const QString& checkpointsFolder,
                                              const Token& cancelled) {
    IntegrationCheck fresh;
    if (report.items.isEmpty() || !snapshotIntegration(fresh, report.roots.front().path, report.roots.at(1).path,
                                                      report.destination, checkpointsFolder, cancelled)) return {};
    const auto& now = fresh.report;
    return {now.roots[0] == report.roots[0] && now.leftTree == report.leftTree,
            now.roots[1] == report.roots[1] && now.rightTree == report.rightTree,
            now.roots[2] == report.roots[2] && now.tree == report.tree};
}

bool integrationCurrent(const IntegrationReport& report, const QString& checkpointsFolder, const Token& cancelled) {
    return checkIntegrationVersions(report, checkpointsFolder, cancelled).current();
}

}  // namespace je
