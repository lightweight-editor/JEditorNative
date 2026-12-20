#include "core/MergeConflicts.h"

#include "core/Comparison.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QStringDecoder>

#include <algorithm>
#include <climits>
#include <iterator>
#include <optional>

namespace je {

namespace {

// git 預設的衝突標記長度（conflict-marker-size）/ git's default conflict marker length (conflict-marker-size).
constexpr int kMarkerSize = 7;
// 三方合併在介面執行緒上顯示，太大的檔案只提供選一邊 / The merge is shown on the UI thread; larger files can only take a side.
constexpr int kMaxMergeBytes = 4 * 1024 * 1024;
constexpr int kStageFields = 3;

QString tr(const char* text) {
    return QCoreApplication::translate("MergeConflicts", text);
}

QString failure(const GitOutput& output) {
    return output.error.isEmpty() ? tr("Git command failed.") : output.error;
}

ConflictChange changeOf(char letter) {
    return letter == 'D' ? ConflictChange::Deleted : letter == 'A' ? ConflictChange::Added : ConflictChange::Modified;
}

// 讀出一個路徑目前的未合併階段 / Read the current unmerged stages of one path.
std::optional<ConflictStages> unmergedStages(const GitContext& context, const QString& path, QString& error) {
    const auto listed = runGitWorker(context, {"--literal-pathspecs", "ls-files", "--unmerged", "-z", "--", path});
    if (!listed.ok) {
        error = failure(listed);
        return std::nullopt;
    }
    const auto stages = parseUnmergedStages(listed.data);
    if (stages.isEmpty()) {
        error = tr("%1 is no longer in conflict.").arg(path);
        return std::nullopt;
    }
    return stages;
}

// 讀出一個階段的內容；二進位或非 UTF-8 時回報錯誤 / Read one stage; binary or non-UTF-8 content is an error.
QString readStage(const GitContext& context, const QByteArray& object, bool& crlf, QString& error) {
    const auto blob = runGitWorker(context, {"cat-file", "blob", QString::fromLatin1(object)}, {}, kMaxMergeBytes);
    if (!blob.ok) {
        error = failure(blob);
        return {};
    }
    if (blob.data.contains('\0')) {
        error = tr("Binary files cannot be merged here. Accept Yours or Accept Theirs instead.");
        return {};
    }
    // 保留開頭的 BOM，寫回時原樣保存 / Keep a leading BOM so it is written back unchanged.
    QStringDecoder decoder(QStringDecoder::Utf8, QStringDecoder::Flag::ConvertInitialBom);
    QString text = decoder(blob.data);
    if (decoder.hasError()) {
        error = tr("Only UTF-8 text can be merged here. Accept Yours or Accept Theirs instead.");
        return {};
    }
    crlf = crlf || blob.data.contains("\r\n");
    return text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
}

// 一組重疊或相鄰的差異：base 範圍與之後兩邊的行號位移 / A group of overlapping or touching hunks.
struct HunkGroup {
    int start = INT_MAX;
    int end = -1;
    int yoursDelta = 0;
    int theirsDelta = 0;
    bool byYours = false;
    bool byTheirs = false;

    void take(const DiffHunk& hunk, bool yours) {
        start = std::min(start, hunk.baseStart);
        end = std::max(end, hunk.baseStart + hunk.baseCount);
        (yours ? yoursDelta : theirsDelta) += hunk.currentCount - hunk.baseCount;
        (yours ? byYours : byTheirs) = true;
    }
};

class MergeBuilder {
public:
    MergeBuilder(const TextComparison& yours, const TextComparison& theirs, ThreeWayMerge& out)
        : base_(yours.left), yours_(yours.right), theirs_(theirs.right), out_(out) {}

    void addGroup(const HunkGroup& group) {
        addUnchanged(group.start);
        MergeChunk chunk;
        chunk.baseStart = group.start;
        chunk.yoursStart = group.start + yoursDelta_;
        chunk.theirsStart = group.start + theirsDelta_;
        chunk.base = base_.mid(group.start, group.end - group.start);
        chunk.yours = yours_.mid(chunk.yoursStart, group.end + group.yoursDelta - chunk.yoursStart);
        chunk.theirs = theirs_.mid(chunk.theirsStart, group.end + group.theirsDelta - chunk.theirsStart);
        using Kind = MergeChunk::Kind;
        chunk.kind = !group.byTheirs ? Kind::Yours
            : !group.byYours         ? Kind::Theirs
            : chunk.yours == chunk.theirs ? Kind::Both
                                          : Kind::Conflict;
        out_.chunks.append(chunk);
        position_ = group.end;
        yoursDelta_ = group.yoursDelta;
        theirsDelta_ = group.theirsDelta;
    }

    void finish() { addUnchanged(static_cast<int>(base_.size())); }

    int yoursDelta() const { return yoursDelta_; }
    int theirsDelta() const { return theirsDelta_; }

private:
    void addUnchanged(int until) {
        if (until <= position_) {
            return;
        }
        MergeChunk chunk;
        chunk.base = base_.mid(position_, until - position_);
        chunk.yours = chunk.base;
        chunk.theirs = chunk.base;
        chunk.baseStart = position_;
        chunk.yoursStart = position_ + yoursDelta_;
        chunk.theirsStart = position_ + theirsDelta_;
        out_.chunks.append(chunk);
        position_ = until;
    }

    const QStringList& base_;
    const QStringList& yours_;
    const QStringList& theirs_;
    ThreeWayMerge& out_;
    int position_ = 0;
    int yoursDelta_ = 0;
    int theirsDelta_ = 0;
};

// 取出下一組：從 base 位置較前的差異開始，吸收所有與它重疊或相鄰的差異（git 也把相鄰的變更視為衝突）。
// Take the next group: start at the earlier hunk and absorb every hunk that overlaps or touches it (git
// treats touching changes as a conflict too).
HunkGroup nextGroup(const QList<DiffHunk>& yours, qsizetype& y, const QList<DiffHunk>& theirs, qsizetype& t,
                    int yoursDelta, int theirsDelta) {
    HunkGroup group;
    group.yoursDelta = yoursDelta;
    group.theirsDelta = theirsDelta;
    if (t >= theirs.size() || (y < yours.size() && yours[y].baseStart <= theirs[t].baseStart)) {
        group.take(yours[y++], true);
    } else {
        group.take(theirs[t++], false);
    }
    for (bool grew = true; grew;) {
        grew = false;
        if (y < yours.size() && yours[y].baseStart <= group.end) {
            group.take(yours[y++], true);
            grew = true;
        }
        if (t < theirs.size() && theirs[t].baseStart <= group.end) {
            group.take(theirs[t++], false);
            grew = true;
        }
    }
    return group;
}

bool isMarker(QStringView line, QChar symbol) {
    if (line.endsWith(u'\r')) {
        line.chop(1);
    }
    if (line.size() < kMarkerSize) {
        return false;
    }
    for (int i = 0; i < kMarkerSize; ++i) {
        if (line[i] != symbol) {
            return false;
        }
    }
    const QStringView rest = line.mid(kMarkerSize);
    // ======= 後面不帶名稱；其他標記後面是空白加名稱 / ======= carries no name; the others are followed by a space and a name.
    return symbol == u'=' ? rest.trimmed().isEmpty() : rest.isEmpty() || rest.front() == u' ';
}

struct MarkerBlock {
    QStringList yours;
    QStringList base;
    QStringList theirs;
    qsizetype end = 0;
};

// 由 <<<<<<< 那一行讀出整個衝突區塊；格式不完整時回傳空值 / Read a whole conflict block from its <<<<<<< line.
std::optional<MarkerBlock> readBlock(const QStringList& lines, qsizetype start) {
    enum class Part { Yours, Base, Theirs };
    MarkerBlock block;
    Part part = Part::Yours;
    for (qsizetype i = start + 1; i < lines.size(); ++i) {
        const QString& line = lines.at(i);
        if (isMarker(line, u'<')) {
            return std::nullopt;
        }
        if (part == Part::Yours && isMarker(line, u'|')) {
            part = Part::Base;
        } else if (part != Part::Theirs && isMarker(line, u'=')) {
            part = Part::Theirs;
        } else if (part == Part::Theirs && isMarker(line, u'>')) {
            block.end = i + 1;
            return block;
        } else {
            (part == Part::Yours ? block.yours : part == Part::Base ? block.base : block.theirs).append(line);
        }
    }
    return std::nullopt;
}

QString marker(QChar symbol, const QString& label) {
    const QString line(kMarkerSize, symbol);
    return label.isEmpty() ? line : line + u' ' + label;
}

}  // namespace

ConflictSides conflictSides(char index, char worktree) {
    return {changeOf(index), changeOf(worktree)};
}

QList<QStringList> conflictResolutionCommands(const QString& path, ConflictSide side, bool sideHasFile) {
    if (!sideHasFile) {
        // 選的那一邊刪除了檔案：連同工作檔一起刪除 / The chosen side deleted the file; remove the working copy too.
        return {{"--literal-pathspecs", "rm", "--force", "--quiet", "--", path}};
    }
    const QString option = side == ConflictSide::Yours ? QStringLiteral("--ours") : QStringLiteral("--theirs");
    return {{"--literal-pathspecs", "checkout", option, "--", path}, {"--literal-pathspecs", "add", "--", path}};
}

bool ConflictStages::isEmpty() const {
    return std::all_of(std::begin(object), std::end(object), [](const QByteArray& id) { return id.isEmpty(); });
}

ConflictStages parseUnmergedStages(const QByteArray& output) {
    ConflictStages stages;
    for (const QByteArray& record : output.split('\0')) {
        const QByteArray header = record.left(record.indexOf('\t'));
        const QList<QByteArray> fields = header.split(' ');
        if (fields.size() != kStageFields) {
            continue;
        }
        const int stage = fields.at(2).toInt() - 1;
        if (stage >= 0 && stage < ConflictStages::kCount) {
            stages.mode[stage] = fields.at(0);
            stages.object[stage] = fields.at(1);
        }
    }
    return stages;
}

QString resolveConflicts(const GitContext& context, const QStringList& paths, ConflictSide side) {
    const int stage = side == ConflictSide::Yours ? ConflictStages::kYours : ConflictStages::kTheirs;
    for (const QString& path : paths) {
        if (context.cancelled && context.cancelled->load()) {
            return tr("Cancelled.");
        }
        QString error;
        const auto stages = unmergedStages(context, path, error);
        if (!stages) {
            return error;
        }
        for (const QStringList& arguments : conflictResolutionCommands(path, side, stages->has(stage))) {
            const auto result = runGitWorker(context, arguments);
            if (!result.ok) {
                return failure(result);
            }
        }
    }
    return {};
}

MergeVersions loadMergeVersions(const GitContext& context, const QString& path) {
    MergeVersions versions;
    const auto stages = unmergedStages(context, path, versions.error);
    if (!stages) {
        return versions;
    }
    if (!stages->has(ConflictStages::kYours) || !stages->has(ConflictStages::kTheirs)) {
        versions.error = tr("One side deleted %1. Accept Yours or Accept Theirs instead.").arg(path);
        return versions;
    }
    for (int stage = 0; stage < ConflictStages::kCount; ++stage) {
        // 一般檔案的模式是 100644 或 100755；連結與子模組無法逐行合併
        // Regular files are 100644 or 100755; links and submodules cannot be merged line by line.
        if (stages->has(stage) && !stages->mode[stage].startsWith("100")) {
            versions.error = tr("Links and submodules cannot be merged here. Accept Yours or Accept Theirs instead.");
            return versions;
        }
    }
    QString* targets[ConflictStages::kCount] = {&versions.base, &versions.yours, &versions.theirs};
    for (int stage = 0; stage < ConflictStages::kCount && versions.error.isEmpty(); ++stage) {
        if (stages->has(stage)) {
            *targets[stage] = readStage(context, stages->object[stage], versions.crlf, versions.error);
        }
    }
    versions.hasBase = stages->has(ConflictStages::kBase);
    return versions;
}

QString writeMergeResult(const GitContext& context, const QString& path, const QString& text, bool crlf) {
    QString error;
    if (!unmergedStages(context, path, error)) {
        return error;
    }
    const QString target = QDir(context.root).filePath(path);
    if (QFileInfo(target).isSymLink()) {
        return tr("%1 is a link; it was not written.").arg(path);
    }
    QString content = text;
    if (crlf) {
        content.replace(u'\n', QStringLiteral("\r\n"));
    }
    const QByteArray bytes = content.toUtf8();
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        return tr("Could not write %1: %2").arg(path, file.errorString());
    }
    const auto added = runGitWorker(context, {"--literal-pathspecs", "add", "--", path});
    return added.ok ? QString() : failure(added);
}

QStringList MergeChunk::merged() const {
    switch (kind) {
    case Kind::Yours:
    case Kind::Both:
        return yours;
    case Kind::Theirs:
        return theirs;
    case Kind::Unchanged:
    case Kind::Conflict:
        break;
    }
    return base;
}

int ThreeWayMerge::conflicts() const {
    return static_cast<int>(std::count_if(chunks.cbegin(), chunks.cend(), [](const MergeChunk& chunk) {
        return chunk.kind == MergeChunk::Kind::Conflict;
    }));
}

ThreeWayMerge mergeThreeWay(const QString& base, const QString& yours, const QString& theirs) {
    const TextComparison left = compareText(base, yours);
    const TextComparison right = compareText(base, theirs);
    ThreeWayMerge merge;
    merge.coarse = left.coarse || right.coarse;
    MergeBuilder builder(left, right, merge);
    qsizetype y = 0;
    qsizetype t = 0;
    while (y < left.hunks.size() || t < right.hunks.size()) {
        builder.addGroup(nextGroup(left.hunks, y, right.hunks, t, builder.yoursDelta(), builder.theirsDelta()));
    }
    builder.finish();
    return merge;
}

QString mergedText(const ThreeWayMerge& merge, const ConflictMarkerLabels& labels) {
    QStringList lines;
    for (const MergeChunk& chunk : merge.chunks) {
        if (chunk.kind != MergeChunk::Kind::Conflict) {
            lines.append(chunk.merged());
            continue;
        }
        lines.append(marker(u'<', labels.yours));
        lines.append(chunk.yours);
        if (labels.withBase) {
            lines.append(marker(u'|', labels.base));
            lines.append(chunk.base);
        }
        lines.append(QString(kMarkerSize, u'='));
        lines.append(chunk.theirs);
        lines.append(marker(u'>', labels.theirs));
    }
    return lines.join(u'\n');
}

ThreeWayMerge parseConflictMarkers(const QString& text) {
    const QStringList lines = text.split(u'\n');
    ThreeWayMerge merge;
    int base = 0;
    int yours = 0;
    int theirs = 0;
    const auto append = [&](MergeChunk chunk) {
        chunk.baseStart = base;
        chunk.yoursStart = yours;
        chunk.theirsStart = theirs;
        base += static_cast<int>(chunk.base.size());
        yours += static_cast<int>(chunk.yours.size());
        theirs += static_cast<int>(chunk.theirs.size());
        merge.chunks.append(std::move(chunk));
    };
    QStringList plain;
    const auto flush = [&] {
        if (!plain.isEmpty()) {
            append({MergeChunk::Kind::Unchanged, plain, plain, plain});
            plain.clear();
        }
    };
    for (qsizetype i = 0; i < lines.size();) {
        const auto block = isMarker(lines.at(i), u'<') ? readBlock(lines, i) : std::nullopt;
        if (!block) {
            plain.append(lines.at(i++));
            continue;
        }
        flush();
        append({MergeChunk::Kind::Conflict, block->base, block->yours, block->theirs});
        i = block->end;
    }
    flush();
    return merge;
}

}  // namespace je
