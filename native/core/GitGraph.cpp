#include "core/GitGraph.h"

#include <algorithm>

namespace je {

namespace {

constexpr char kRecordSeparator = '\x1e';
constexpr qsizetype kFieldCount = 7;
// 欄數上限：很亂的歷史也不會畫出上百條線 / A lane cap, so a tangled history never draws hundreds of lines.
constexpr int kMaxLanes = 40;

QStringList splitRefs(const QString& decoration) {
    QStringList refs;
    for (QString ref : decoration.split(QStringLiteral(", "), Qt::SkipEmptyParts)) {
        ref.remove(QStringLiteral("HEAD -> "));
        if (!ref.startsWith(QStringLiteral("tag: ")) || ref.size() > QStringLiteral("tag: ").size()) {
            refs.append(ref.trimmed());
        }
    }
    return refs;
}

}  // namespace

QString gitLogFormat() {
    return QStringLiteral("--format=%H%x00%h%x00%P%x00%an%x00%at%x00%D%x00%s%x1e");
}

QList<GitLogCommit> parseGitLogRecords(const QByteArray& output) {
    QList<GitLogCommit> commits;
    for (QByteArray record : output.split(kRecordSeparator)) {
        record = record.trimmed();
        const QList<QByteArray> fields = record.split('\0');
        if (fields.size() < kFieldCount) {
            continue;
        }
        GitLogCommit commit;
        commit.hash = QString::fromUtf8(fields[0]);
        commit.shortHash = QString::fromUtf8(fields[1]);
        commit.parents = QString::fromUtf8(fields[2]).split(u' ', Qt::SkipEmptyParts);
        commit.author = QString::fromUtf8(fields[3]);
        commit.time = fields[4].toLongLong();
        commit.refs = splitRefs(QString::fromUtf8(fields[5]));
        commit.subject = QString::fromUtf8(fields[6]);
        commits.append(commit);
    }
    return commits;
}

namespace {

// 中段：同一個提交佔用的多條欄收成一條；回傳每條上方欄位對到的中段位置
// The middle state: several lanes waiting for this commit merge into one; returns where each upper
// lane goes in the middle state.
QList<int> collapseIntoNode(const QStringList& lanes, const QString& hash, QStringList& middle, int& nodeMid) {
    QList<int> mapping;
    nodeMid = -1;
    for (const QString& lane : lanes) {
        if (lane == hash) {
            if (nodeMid < 0) {
                nodeMid = static_cast<int>(middle.size());
                middle.append(lane);
            }
            mapping.append(nodeMid);
        } else {
            mapping.append(static_cast<int>(middle.size()));
            middle.append(lane);
        }
    }
    return mapping;
}

GraphRow layoutRow(const GitLogCommit& commit, QStringList& lanes) {
    GraphRow row;
    const bool known = lanes.contains(commit.hash);
    if (!known) {
        lanes.append(commit.hash);
    }
    QStringList middle;
    const QList<int> mapping = collapseIntoNode(lanes, commit.hash, middle, row.lane);
    for (qsizetype i = 0; i < mapping.size(); ++i) {
        // 新開的欄沒有從上面進來的線 / A lane opened here has no line coming from above.
        if (known || i != lanes.size() - 1) {
            row.upper.append({static_cast<int>(i), mapping[i]});
        }
    }
    QStringList bottom = middle;
    if (commit.parents.isEmpty()) {
        bottom.removeAt(row.lane);
    } else {
        bottom[row.lane] = commit.parents.first();
        for (qsizetype p = 1; p < commit.parents.size(); ++p) {
            if (!bottom.contains(commit.parents[p]) && bottom.size() < kMaxLanes) {
                bottom.append(commit.parents[p]);
            }
        }
    }
    for (qsizetype j = 0; j < middle.size(); ++j) {
        if (j == row.lane) {
            continue;
        }
        const int target = commit.parents.isEmpty() && j > row.lane ? static_cast<int>(j) - 1 : static_cast<int>(j);
        row.lower.append({static_cast<int>(j), target});
    }
    for (const QString& parent : commit.parents) {
        const qsizetype target = bottom.indexOf(parent);
        if (target >= 0) {
            row.lower.append({row.lane, static_cast<int>(target)});
        }
    }
    row.width = static_cast<int>(std::max({lanes.size(), middle.size(), bottom.size(), qsizetype{1}}));
    lanes = bottom;
    return row;
}

}  // namespace

QList<GraphRow> layoutGraph(const QList<GitLogCommit>& commits, QStringList& lanes) {
    QList<GraphRow> rows;
    rows.reserve(commits.size());
    for (const GitLogCommit& commit : commits) {
        rows.append(layoutRow(commit, lanes));
    }
    return rows;
}

}  // namespace je
