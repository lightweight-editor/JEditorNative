#include "core/GitPatch.h"

#include <QCryptographicHash>
#include <QRegularExpression>

#include <limits>
#include <optional>

namespace je {

namespace {

QByteArray digest(QByteArrayView bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

bool validBody(const QByteArray& body, int removed, int added) {
    for (qsizetype pos = 0; pos < body.size();) {
        const auto end = body.indexOf('\n', pos);
        if (end < 0) {
            return false;
        }
        switch (body.at(pos)) {
            case '-': --removed; break;
            case '+': --added; break;
            case '\\': break;
            default: return false;
        }
        pos = end + 1;
    }
    return removed == 0 && added == 0;
}

std::optional<GitHunk> parseHunk(const QByteArray& data, qsizetype pos, qsizetype end) {
    static const QRegularExpression pattern(QStringLiteral(R"(^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@)"));
    const auto lineEnd = data.indexOf('\n', pos);
    const auto match = pattern.match(QString::fromLatin1(data.mid(pos, lineEnd - pos)));
    if (lineEnd < 0 || !match.hasMatch()) {
        return {};
    }
    int fields[4] = {0, 1, 0, 1};
    for (int n = 0; n < 4; ++n) {
        if (match.capturedStart(n + 1) >= 0) {
            bool ok = false;
            fields[n] = match.captured(n + 1).toInt(&ok);
            if (!ok || fields[n] > std::numeric_limits<int>::max() / 2) {
                return {};
            }
        }
    }
    QByteArray body = data.mid(lineEnd + 1, end - lineEnd - 1);
    if (!validBody(body, fields[1], fields[3]) || (fields[1] == 0 && fields[3] == 0)) {
        return {};
    }
    return GitHunk{fields[0], fields[1], fields[2], fields[3], body, digest(body)};
}

}  // namespace

GitPatch parseGitPatch(const QString& path, const QByteArray& data) {
    const auto first = data.indexOf("\n@@ -");
    if (path.isEmpty() || data.size() > kMaxGitPatchBytes || first < 0 ||
        !data.startsWith("diff --git ") || data.contains("\ndiff --git ") || data.contains('\0')) {
        return {};
    }
    const auto header = data.first(first + 1);
    if (!header.contains("\n--- a/") || !header.contains("\n+++ b/") ||
        header.contains("\nold mode ") || header.contains("\nnew mode ") ||
        (!header.contains(" 100644\n") && !header.contains(" 100755\n"))) {
        return {};
    }
    GitPatch patch{path, digest(data), header, {}};
    for (auto pos = first + 1; pos < data.size();) {
        const auto next = data.indexOf("\n@@ -", pos);
        const auto end = next < 0 ? data.size() : next + 1;
        const auto hunk = parseHunk(data, pos, end);
        if (!hunk || patch.hunks.size() >= kMaxGitHunks) {
            return {};
        }
        patch.hunks.append(*hunk);
        pos = end;
    }
    return patch;
}

QByteArray GitPatch::selected(const QSet<int>& indexes) const {
    if (indexes.isEmpty() || indexes.size() > hunks.size()) {
        return {};
    }
    QByteArray result = header;
    int delta = 0;
    int found = 0;
    for (int index = 0; index < hunks.size(); ++index) {
        if (!indexes.contains(index)) {
            continue;
        }
        const auto& hunk = hunks.at(index);
        // 未勾選的前段增刪不會移動目標位置。零行範圍以插入點前一行編號。
        // Skipped edits do not shift later hunks. Empty ranges count from the preceding line.
        const auto start = hunk.oldStart + delta + (hunk.oldCount == 0) - (hunk.count == 0);
        result += "@@ -" + QByteArray::number(hunk.oldStart) + ',' + QByteArray::number(hunk.oldCount)
            + " +" + QByteArray::number(start) + ',' + QByteArray::number(hunk.count) + " @@\n";
        result += hunk.body;
        delta += hunk.count - hunk.oldCount;
        ++found;
    }
    return found == indexes.size() ? result : QByteArray{};
}

}  // namespace je
