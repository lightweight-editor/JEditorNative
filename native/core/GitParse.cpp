#include "core/GitParse.h"

#include <QDir>
#include <QHash>
#include <QFileInfo>

#include <algorithm>
#include <vector>

namespace je {

namespace {

// porcelain v2 每種紀錄在路徑之前有幾個以空白分隔的欄位
// How many space-separated fields come before the path in each porcelain v2 record.
constexpr int kOrdinaryFields = 8;
constexpr int kRenameFields = 9;
constexpr int kUnmergedFields = 10;
constexpr int kStatusLetters = 2;
// 「1 XY S..U」：第三個欄位以 S 開頭的是 submodule / "1 XY S..U": a third field starting with S is a submodule.
constexpr int kSubmoduleField = 5;

// 跳過 fields 個欄位，回傳其後的路徑（路徑本身可以含空白）
// Skip fields fields and return the path after them (the path itself may contain spaces).
QString pathAfterFields(const QByteArray& record, int fields) {
    qsizetype at = 0;
    for (int i = 0; i < fields && at >= 0; ++i) {
        at = record.indexOf(' ', at);
        if (at >= 0) {
            ++at;
        }
    }
    return at < 0 ? QString() : QString::fromUtf8(record.mid(at));
}

void parseHeader(const QByteArray& record, GitStatus& status) {
    const QList<QByteArray> parts = record.split(' ');
    const QByteArray key = parts.value(1);
    const QString value = QString::fromUtf8(parts.value(2));
    if (key == "branch.oid") {
        status.headOid = value == QStringLiteral("(initial)") ? QString() : value;
    } else if (key == "branch.head") {
        status.branch = value == QStringLiteral("(detached)") ? QString() : value;
    } else if (key == "branch.upstream") {
        status.upstream = value;
    } else if (key == "branch.ab") {
        status.ahead = parts.value(2).mid(1).toInt();
        status.behind = parts.value(3).mid(1).toInt();
    }
}

GitFileStatus trackedEntry(const QByteArray& record, int fields) {
    GitFileStatus entry;
    const QByteArray letters = record.mid(2, kStatusLetters);
    entry.index = letters.size() > 0 ? letters[0] : '.';
    entry.worktree = letters.size() > 1 ? letters[1] : '.';
    entry.submodule = record.mid(kSubmoduleField, 1) == "S";
    entry.path = pathAfterFields(record, fields);
    return entry;
}

}  // namespace

GitStatus parseGitStatus(const QByteArray& output) {
    GitStatus status;
    const QList<QByteArray> records = output.split('\0');
    for (qsizetype i = 0; i < records.size(); ++i) {
        const QByteArray& record = records[i];
        if (record.size() < 2) {
            continue;
        }
        switch (record[0]) {
        case '#':
            parseHeader(record, status);
            break;
        case '1':
            status.files.append(trackedEntry(record, kOrdinaryFields));
            break;
        case '2': {
            // 改名紀錄的原路徑是下一筆以 NUL 分隔的紀錄 / A rename's original path is the next NUL-separated record.
            GitFileStatus entry = trackedEntry(record, kRenameFields);
            entry.originalPath = QString::fromUtf8(records.value(++i));
            status.files.append(entry);
            break;
        }
        case 'u': {
            GitFileStatus entry = trackedEntry(record, kUnmergedFields);
            entry.conflicted = true;
            status.files.append(entry);
            break;
        }
        case '?': {
            GitFileStatus entry;
            entry.path = QString::fromUtf8(record.mid(2));
            entry.untracked = true;
            entry.index = '?';
            entry.worktree = '?';
            status.files.append(entry);
            break;
        }
        default:
            break;
        }
    }
    return status;
}

QList<GitBranch> parseGitBranches(const QByteArray& output) {
    static const QString localPrefix = QStringLiteral("refs/heads/");
    static const QString remotePrefix = QStringLiteral("refs/remotes/");
    QList<GitBranch> branches;
    for (const QByteArray& line : output.split('\n')) {
        const QList<QByteArray> fields = line.trimmed().split('\0');
        const QString ref = QString::fromUtf8(fields.value(1));
        GitBranch branch;
        branch.current = fields.value(0) == "*";
        branch.upstream = QString::fromUtf8(fields.value(2));
        if (ref.startsWith(localPrefix)) {
            branch.name = ref.mid(localPrefix.size());
        } else if (ref.startsWith(remotePrefix) && !ref.endsWith(QStringLiteral("/HEAD"))) {
            branch.name = ref.mid(remotePrefix.size());
            branch.remote = true;
        } else {
            continue;
        }
        branches.append(branch);
    }
    return branches;
}

GitOperation detectGitOperation(const QString& gitDir) {
    const QDir dir(gitDir);
    if (dir.exists(QStringLiteral("rebase-merge")) || dir.exists(QStringLiteral("rebase-apply"))) {
        return GitOperation::Rebase;
    }
    if (QFileInfo::exists(dir.filePath(QStringLiteral("MERGE_HEAD")))) {
        return GitOperation::Merge;
    }
    if (QFileInfo::exists(dir.filePath(QStringLiteral("CHERRY_PICK_HEAD")))) {
        return GitOperation::CherryPick;
    }
    if (QFileInfo::exists(dir.filePath(QStringLiteral("REVERT_HEAD")))) {
        return GitOperation::Revert;
    }
    return GitOperation::None;
}

namespace {

// Myers 演算法的輸入：去掉共同頭尾後剩下的中段
// The input of Myers' algorithm: what is left once the common head and tail are trimmed.
struct DiffRange {
    const QStringList& base;
    const QStringList& current;
    int offset;
    int baseLength;
    int currentLength;

    bool same(int x, int y) const { return base[offset + x] == current[offset + y]; }
};

// 每一步 d 結束時的 V 陣列切片，k 從 -(d+1) 到 d+1
// The V array after each step d, sliced to k from -(d+1) to d+1.
using Trace = std::vector<std::vector<int>>;

int traced(const Trace& trace, int d, int k) {
    return trace[static_cast<std::size_t>(d)][static_cast<std::size_t>(k + d + 1)];
}

// 往前搜尋最短編輯路徑；找到時回傳步數，超過上限回傳 -1
// Search forward for the shortest edit path; returns its length, or -1 past the limit.
int searchPath(const DiffRange& range, int maxDifferences, Trace& trace) {
    const int n = range.baseLength;
    const int m = range.currentLength;
    const int offset = maxDifferences + 1;
    std::vector<int> v(static_cast<std::size_t>(2 * offset + 1), 0);
    const auto at = [&v, offset](int k) -> int& { return v[static_cast<std::size_t>(k + offset)]; };
    for (int d = 0; d <= maxDifferences; ++d) {
        trace.emplace_back(v.begin() + (offset - d - 1), v.begin() + (offset + d + 2));
        for (int k = -d; k <= d; k += 2) {
            int x = (k == -d || (k != d && at(k - 1) < at(k + 1))) ? at(k + 1) : at(k - 1) + 1;
            int y = x - k;
            while (x < n && y < m && range.same(x, y)) {
                ++x;
                ++y;
            }
            at(k) = x;
            if (x >= n && y >= m) {
                return d;
            }
        }
    }
    return -1;
}

// 從終點往回走，標出被刪掉與被插入的行 / Walk back from the end, marking deleted and inserted lines.
void backtrack(const DiffRange& range, const Trace& trace, int length, std::vector<bool>& deleted,
               std::vector<bool>& inserted) {
    int x = range.baseLength;
    int y = range.currentLength;
    for (int d = length; d > 0; --d) {
        const int k = x - y;
        const bool down = k == -d || (k != d && traced(trace, d, k - 1) < traced(trace, d, k + 1));
        const int previousK = down ? k + 1 : k - 1;
        const int previousX = traced(trace, d, previousK);
        const int previousY = previousX - previousK;
        while (x > previousX && y > previousY) {
            --x;
            --y;
        }
        if (down) {
            inserted[static_cast<std::size_t>(previousY)] = true;
        } else {
            deleted[static_cast<std::size_t>(previousX)] = true;
        }
        x = previousX;
        y = previousY;
    }
}

// 把相鄰的刪除與插入併成兩邊範圍都保留的差異 / Join adjacent deletions and insertions into hunks with both ranges.
QList<DiffHunk> groupHunks(const DiffRange& range, const std::vector<bool>& deleted, const std::vector<bool>& inserted) {
    QList<DiffHunk> hunks;
    const auto isDeleted = [&deleted](int i) { return deleted[static_cast<std::size_t>(i)]; };
    const auto isInserted = [&inserted](int j) { return inserted[static_cast<std::size_t>(j)]; };
    int i = 0;
    int j = 0;
    while (i < range.baseLength || j < range.currentLength) {
        const bool changed = (i < range.baseLength && isDeleted(i)) || (j < range.currentLength && isInserted(j));
        if (!changed) {
            ++i;
            ++j;
            continue;
        }
        const int baseStart = i;
        const int currentStart = j;
        while ((i < range.baseLength && isDeleted(i)) || (j < range.currentLength && isInserted(j))) {
            while (i < range.baseLength && isDeleted(i)) {
                ++i;
            }
            while (j < range.currentLength && isInserted(j)) {
                ++j;
            }
        }
        hunks.append({range.offset + baseStart, i - baseStart, range.offset + currentStart, j - currentStart});
    }
    return hunks;
}

LineChange toLineChange(int baseCount, int currentStart, int currentCount) {
    if (currentCount == 0) {
        return {currentStart, 0, LineChangeKind::Deleted};
    }
    return {currentStart, currentCount, baseCount == 0 ? LineChangeKind::Added : LineChangeKind::Modified};
}

}  // namespace

QList<LineChange> diffLines(const QStringList& base, const QStringList& current, int maxDifferences) {
    QList<LineChange> changes;
    for (const DiffHunk& hunk : diffHunks(base, current, maxDifferences)) {
        changes.append(toLineChange(hunk.baseCount, hunk.currentStart, hunk.currentCount));
    }
    return changes;
}

QList<DiffHunk> diffHunks(const QStringList& base, const QStringList& current, int maxDifferences) {
    int head = 0;
    const int shorter = static_cast<int>(std::min(base.size(), current.size()));
    while (head < shorter && base[head] == current[head]) {
        ++head;
    }
    int tail = 0;
    while (tail < shorter - head && base[base.size() - 1 - tail] == current[current.size() - 1 - tail]) {
        ++tail;
    }
    const DiffRange range{base, current, head, static_cast<int>(base.size()) - head - tail,
                          static_cast<int>(current.size()) - head - tail};
    Trace trace;
    const int length = searchPath(range, maxDifferences, trace);
    if (length < 0) {
        return {};
    }
    std::vector<bool> deleted(static_cast<std::size_t>(range.baseLength), false);
    std::vector<bool> inserted(static_cast<std::size_t>(range.currentLength), false);
    backtrack(range, trace, length, deleted, inserted);
    return groupHunks(range, deleted, inserted);
}

std::optional<DiffHunk> hunkAtLine(const QList<DiffHunk>& hunks, int line) {
    for (const DiffHunk& hunk : hunks) {
        const int end = hunk.currentStart + std::max(hunk.currentCount, 1);
        if (line >= hunk.currentStart && line < end) {
            return hunk;
        }
    }
    return std::nullopt;
}

QStringList revertHunk(const QStringList& base, const QStringList& current, const DiffHunk& hunk) {
    QStringList result = current.mid(0, hunk.currentStart);
    result.append(base.mid(hunk.baseStart, hunk.baseCount));
    result.append(current.mid(hunk.currentStart + hunk.currentCount));
    return result;
}

QList<SideBySideRow> alignSideBySide(const QStringList& base, const QStringList& current, const QList<DiffHunk>& hunks) {
    QList<SideBySideRow> rows;
    int left = 0;
    int right = 0;
    const auto addSame = [&](int untilLeft) {
        while (left < untilLeft) {
            rows.append({base[left], current[right], left, right, SideBySideRow::Kind::Same});
            ++left;
            ++right;
        }
    };
    for (const DiffHunk& hunk : hunks) {
        addSame(hunk.baseStart);
        const int height = std::max(hunk.baseCount, hunk.currentCount);
        for (int row = 0; row < height; ++row) {
            const bool hasLeft = row < hunk.baseCount;
            const bool hasRight = row < hunk.currentCount;
            const auto kind = hasLeft && hasRight ? SideBySideRow::Kind::Changed
                              : hasLeft           ? SideBySideRow::Kind::Removed
                                                  : SideBySideRow::Kind::Added;
            rows.append({hasLeft ? base[left + row] : QString(), hasRight ? current[right + row] : QString(),
                         hasLeft ? left + row : -1, hasRight ? right + row : -1, kind});
        }
        left += hunk.baseCount;
        right += hunk.currentCount;
    }
    addSame(static_cast<int>(base.size()));
    return rows;
}

bool BlameLine::uncommitted() const {
    return !commit.isEmpty() && commit.count(u'0') == commit.size();
}

QList<BlameLine> parseBlamePorcelain(const QByteArray& output) {
    // 每段以「提交 原行 最終行 [行數]」開頭；同一提交的作者等資訊只出現第一次，之後要查表
    // Each entry starts with "commit original final [count]"; a commit's author and the like appear
    // only the first time, so they are looked up afterwards.
    QHash<QString, BlameLine> commits;
    QList<std::pair<int, QString>> finalLines;
    QString commit;
    for (const QByteArray& raw : output.split('\n')) {
        if (raw.startsWith('\t')) {
            continue;
        }
        const QString line = QString::fromUtf8(raw);
        const QStringList fields = line.split(u' ');
        constexpr qsizetype kHashLength = 40;
        if (fields.size() >= 3 && fields[0].size() == kHashLength) {
            commit = fields[0];
            finalLines.append({fields[2].toInt() - 1, commit});
            commits[commit].commit = commit;
        } else if (line.startsWith(QStringLiteral("author "))) {
            commits[commit].author = line.mid(QStringLiteral("author ").size());
        } else if (line.startsWith(QStringLiteral("author-time "))) {
            commits[commit].authorTime = line.mid(QStringLiteral("author-time ").size()).toLongLong();
        } else if (line.startsWith(QStringLiteral("summary "))) {
            commits[commit].summary = line.mid(QStringLiteral("summary ").size());
        }
    }
    QList<BlameLine> result(finalLines.size());
    for (const auto& [index, hash] : finalLines) {
        if (index >= 0 && index < result.size()) {
            result[index] = commits.value(hash);
        }
    }
    return result;
}

QList<GitCommitInfo> parseGitLog(const QByteArray& output) {
    QList<GitCommitInfo> commits;
    constexpr qsizetype kFields = 5;
    for (const QByteArray& raw : output.split('\n')) {
        const QList<QByteArray> fields = raw.split('\0');
        if (fields.size() >= kFields) {
            commits.append({QString::fromUtf8(fields[0]), QString::fromUtf8(fields[1]), QString::fromUtf8(fields[2]),
                            QString::fromUtf8(fields[3]), QString::fromUtf8(fields[4])});
        }
    }
    return commits;
}

QList<GitStash> parseStashList(const QByteArray& output) {
    QList<GitStash> stashes;
    for (const QByteArray& raw : output.split('\n')) {
        const qsizetype separator = raw.indexOf('\0');
        if (separator > 0) {
            stashes.append({QString::fromUtf8(raw.left(separator)), QString::fromUtf8(raw.mid(separator + 1))});
        }
    }
    return stashes;
}

}  // namespace je
