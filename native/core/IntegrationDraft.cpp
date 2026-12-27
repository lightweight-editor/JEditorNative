#include "core/IntegrationDraft.h"

#include "core/LspTypes.h"
#include "core/TextEncodings.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <algorithm>

namespace je {
namespace {

constexpr int kDiffLimit = 1024;
constexpr int kLineLimit = 50000;
using Issue = AdoptionIssue;

QString tr(const char* text) {
    return QCoreApplication::translate("IntegrationDraft", text);
}

bool supported(const QString& text) {
    return text.size() <= kAdoptionBytes && text.count(u'\n') <= kLineLimit && text.isValidUtf16()
        && !text.contains(QChar::Null) && !text.contains(u'\r') && !text.contains(QChar::ParagraphSeparator)
        && !text.contains(QChar::LineSeparator) && text.toUtf8().size() <= kAdoptionBytes;
}

// 用帶換行的行切片與比對畫面共用座標，並保留最後一行是否換行。
// Retain terminators to match the comparison's coordinates and distinguish an unterminated last line.
struct Lines {
    QStringList text;
    QList<int> offsets{0};

    explicit Lines(const QString& source) {
        while (offsets.last() < source.size()) {
            const int start = offsets.last();
            const int newline = static_cast<int>(source.indexOf(u'\n', start));
            const int end = newline < 0 ? static_cast<int>(source.size()) : newline + 1;
            text.append(source.mid(start, end - start));
            offsets.append(end);
        }
    }

    bool contains(const OverlapRange& part) const {
        return part.start >= 0 && part.count >= 0 && part.start <= text.size() && part.count <= text.size() - part.start
            && text.mid(part.start, part.count).join(QString()) == part.text;
    }
};

struct Mapped {
    int start;
    int count;
    bool crosses = false;
};

Mapped mapRange(const OverlapRange& base, const QList<DiffHunk>& changes) {
    Mapped mapped{base.start, base.count};
    const int end = base.start + base.count;
    for (const auto& hunk : changes) {
        const int last = hunk.baseStart + hunk.baseCount;
        const int delta = hunk.currentCount - hunk.baseCount;
        if (!base.count && hunk.baseStart == base.start && !hunk.baseCount) {
            mapped.count = hunk.currentCount;
        } else if (last <= base.start) {
            mapped.start += delta;
        } else if (hunk.baseStart >= end) {
            break;
        } else if (hunk.baseStart < base.start || last > end) {
            mapped.crosses = true;
            break;
        } else {
            mapped.count += delta;
        }
    }
    return mapped;
}

// 比對完整行。純插入也必須有唯一的左右邊界，檔案開頭與結尾可當作邊界。
// Match whole lines. An insertion needs one unique pair of boundaries, including file edges.
Issue anchored(const QString& buffer, const Lines& base, const OverlapRange& original, const AdoptionEdit& edit) {
    const int end = original.start + original.count;
    const QString left = base.text.value(original.start - 1), right = base.text.value(end);
    const QString key = left + edit.before + right;
    const auto expected = edit.start - left.size();
    const auto whole = [&](qsizetype position) {
        return position >= 0 && (!position || buffer.at(position - 1) == u'\n') &&
               (key.endsWith(u'\n') || position + key.size() == buffer.size());
    };
    if (key.isEmpty() || expected > buffer.size() || !whole(expected) || QStringView(buffer).mid(expected, key.size()) != key) {
        return Issue::Missing;
    }
    if (edit.before.isEmpty() && (left.isEmpty() || right.isEmpty())) {
        const bool edge = left.isEmpty() ? edit.start == 0 : edit.start == buffer.size();
        return edge ? Issue::Ready : Issue::Missing;
    }
    for (qsizetype i = buffer.indexOf(key); i >= 0; i = buffer.indexOf(key, i + 1)) {
        if (i != expected && whole(i)) {
            return Issue::Ambiguous;
        }
    }
    return Issue::Ready;
}

bool nearLocal(const Mapped& range, const QList<DiffHunk>& local) {
    return std::any_of(local.cbegin(), local.cend(), [range](const DiffHunk& hunk) {
        return range.start <= hunk.currentStart + hunk.currentCount && range.start + range.count >= hunk.currentStart;
    });
}

bool overlapsLocal(const Mapped& range, const QList<DiffHunk>& local) {
    return std::any_of(local.cbegin(), local.cend(), [range](const DiffHunk& hunk) {
        if (!range.count && !hunk.currentCount) return range.start == hunk.currentStart;
        return range.start < hunk.currentStart + hunk.currentCount && range.start + range.count > hunk.currentStart;
    });
}

QString withFinalNewline(QString text, const QString& buffer) {
    if (!text.isEmpty() && text.endsWith(u'\n') != buffer.endsWith(u'\n')) {
        if (buffer.endsWith(u'\n')) {
            text.append(u'\n');
        } else {
            text.chop(1);
        }
    }
    return text;
}

struct Placement {
    int index;
    Issue issue = Issue::Missing;
    AdoptionEdit edit{};
    bool localRegion = false;
};

struct Context {
    const Lines& base;
    const Lines& current;
    const QString& buffer;
    const QList<DiffHunk>& changes;
    const QList<DiffHunk>& local;
};

Placement locate(const Context& context, const AdoptionPart& part, int index) {
    Placement result{index};
    const auto& before = part.segment.base;
    const auto& after = part.right ? part.segment.right : part.segment.left;
    const auto mapped = mapRange(before, context.changes);
    const bool local = nearLocal(mapped, context.local);
    if (mapped.crosses || mapped.start < 0 || mapped.count < 0 || mapped.start + mapped.count > context.current.text.size()) {
        result.issue = local ? Issue::LocalOverlap : Issue::Missing;
        return result;
    }
    auto& edit = result.edit;
    edit.start = context.current.offsets.at(mapped.start);
    const auto end = context.current.offsets.at(mapped.start + mapped.count);
    edit.before = context.buffer.mid(edit.start, end - edit.start);
    edit.after = end == context.buffer.size() ? withFinalNewline(after.text, context.buffer) : after.text;
    result.issue = anchored(context.buffer, context.base, before, edit);
    if (result.issue == Issue::Ready && edit.before == edit.after) {
        result.issue = Issue::Already;
    } else if (result.issue != Issue::Ambiguous
               && (result.issue != Issue::Ready || edit.before != before.text || overlapsLocal(mapped, context.local))) {
        result.localRegion = local && result.issue == Issue::Ready;
        result.issue = local ? Issue::LocalOverlap : Issue::Missing;
    }
    return result;
}

int endOf(const AdoptionEdit& edit) {
    return edit.start + static_cast<int>(edit.before.size());
}

Issue touching(const AdoptionEdit& first, const AdoptionEdit& next) {
    if (first.start == next.start && first.before.isEmpty() && next.before.isEmpty()) {
        return Issue::SameInsertion;
    }
    return endOf(first) == next.start ? Issue::Adjacent : Issue::Overlap;
}

AdoptionRegion group(const QString& buffer, const QList<Placement>& placements, int& first, const QList<AdoptionPart>& parts) {
    AdoptionRegion region;
    region.selectionSize = static_cast<int>(parts.size());
    const auto& initial = placements.at(first);
    region.edit = initial.edit;
    region.issue = initial.issue;
    int end = endOf(initial.edit);
    const int start = initial.edit.start;
    int last = first;
    do {
        const auto& item = placements.at(last);
        region.parts.append(item.index);
        if (item.localRegion) {
            region.localRegion = true;
            region.issue = Issue::LocalOverlap;
        } else if (item.edit != initial.edit && region.issue == Issue::Ready) {
            region.issue = touching(initial.edit, item.edit);
        }
        end = std::max(end, endOf(item.edit));
        ++last;
    } while (last < placements.size() && placements.at(last).edit.start <= end);
    region.edit.before = buffer.mid(start, end - start);
    const OverlapRange* previous = nullptr;
    for (int index : std::as_const(region.parts)) {
        const auto& segment = parts.at(index).segment;
        if (!previous || previous->start != segment.base.start || previous->count != segment.base.count) {
            region.left += segment.left.text;
            region.right += segment.right.text;
            previous = &segment.base;
        }
    }
    if (region.conflict()) {
        region.edit.after = region.edit.before;
    }
    first = last;
    return region;
}

bool applyResolutions(AdoptionPlan& plan, const QList<AdoptionResolution>& resolutions) {
    for (const auto& resolution : resolutions) {
        const auto match = [&](const AdoptionRegion& region) {
            return region.parts == resolution.parts && region.selectionSize == resolution.selectionSize
                && region.edit.start == resolution.start && region.edit.before == resolution.before
                && region.left == resolution.left && region.right == resolution.right;
        };
        auto it = std::find_if(plan.regions.begin(), plan.regions.end(), match);
        if (it == plan.regions.end() || !it->conflict() || it->manual || it->skipped) {
            return false;
        }
        if (resolution.replacement) {
            it->edit.after = *resolution.replacement;
            it->manual = true;
        } else {
            it->skipped = true;
        }
    }
    return true;
}

std::optional<QString> editedBuffer(const QString& buffer, const QList<AdoptionEdit>& edits) {
    if (edits.isEmpty() || edits.size() > kAdoptionChanges || !supported(buffer)) {
        return {};
    }
    int last = -1;
    auto bytes = buffer.toUtf8().size();
    for (const auto& edit : edits) {
        if (edit.start <= last || edit.start > buffer.size() || edit.before.size() > buffer.size() - edit.start
            || QStringView(buffer).mid(edit.start, edit.before.size()) != edit.before || edit.before == edit.after
            || !edit.before.isValidUtf16() || !supported(edit.after)
            || (edit.start < buffer.size() && buffer.at(edit.start).isLowSurrogate())) {
            return {};
        }
        last = endOf(edit);
        bytes += edit.after.toUtf8().size() - edit.before.toUtf8().size();
    }
    if (bytes > kAdoptionBytes) {
        return {};
    }
    QString preview = buffer;
    for (auto it = edits.crbegin(); it != edits.crend(); ++it) {
        preview.replace(it->start, it->before.size(), it->after);
    }
    if (!supported(preview) || (!preview.isEmpty() && preview.endsWith(u'\n') != buffer.endsWith(u'\n'))) {
        return {};
    }
    return preview;
}

void finishPlan(AdoptionPlan& plan, const QString& buffer) {
    QList<AdoptionEdit> edits;
    for (const auto& region : std::as_const(plan.regions)) {
        if (region.skipped || region.issue == Issue::Already) {
            continue;
        }
        if (region.issue != Issue::Ready && !region.manual) {
            return;
        }
        if (region.edit.before != region.edit.after) {
            edits.append(region.edit);
        }
    }
    if (edits.isEmpty()) {
        return;
    }
    const auto preview = editedBuffer(buffer, edits);
    if (!preview) {
        plan.error = tr("Keep the final newline and stay within the UTF-8 file limit.");
        return;
    }
    plan.preview = *preview;
    plan.edits = edits;
}

}  // namespace

bool AdoptionRegion::conflict() const {
    return localRegion || issue == Issue::Adjacent || issue == Issue::Overlap || issue == Issue::SameInsertion;
}

AdoptionResolution AdoptionRegion::resolve(std::optional<QString> text) const {
    return {parts, selectionSize, edit.start, edit.before, left, right, std::move(text)};
}

bool validAdoptionSelection(const QList<ChangeRef>& refs) {
    if (refs.isEmpty() || refs.size() > kAdoptionChanges) {
        return false;
    }
    QSet<QString> paths;
    for (const auto& ref : refs) {
        paths.insert(ref.path);
    }
    return paths.size() <= kAdoptionFiles;
}

bool validAdoptionEdits(const QString& buffer, const QList<AdoptionEdit>& edits) {
    return editedBuffer(buffer, edits).has_value();
}

AdoptionPlan planAdoption(const AdoptionInputs& inputs, const QString& buffer, const QList<AdoptionResolution>& resolutions) {
    AdoptionPlan plan;
    plan.preview = buffer;
    if (inputs.parts.isEmpty() || inputs.parts.size() > kAdoptionChanges || !supported(inputs.ancestor)
        || !supported(inputs.saved) || !supported(buffer)) {
        plan.error = tr("Select up to 100 changes in UTF-8 files of at most 256 KiB.");
        return plan;
    }
    const Lines base(inputs.ancestor), saved(inputs.saved), current(buffer);
    const auto changes = diffHunks(base.text, current.text, kDiffLimit);
    plan.local = diffHunks(saved.text, current.text, kDiffLimit);
    if ((changes.isEmpty() && inputs.ancestor != buffer) || (plan.local.isEmpty() && inputs.saved != buffer)) {
        plan.error = tr("Diff limit reached");
        return plan;
    }
    const int count = static_cast<int>(inputs.parts.size());
    QList<Placement> placements;
    for (int i = 0; i < count; ++i) {
        const auto& part = inputs.parts.at(i);
        if (!base.contains(part.segment.base) || !supported(part.right ? part.segment.right.text : part.segment.left.text)) {
            plan.error = tr("The edits no longer fit the document. Preview again.");
            return plan;
        }
        const auto item = locate({base, current, buffer, changes, plan.local}, part, i);
        if (item.issue == Issue::Ready || item.localRegion) {
            placements.append(item);
        } else {
            plan.regions.append(AdoptionRegion{{i}, count, item.issue, item.edit, {}, {}});
        }
    }
    std::sort(placements.begin(), placements.end(), [](const auto& a, const auto& b) {
        return a.edit.start == b.edit.start ? a.index < b.index : a.edit.start < b.edit.start;
    });
    for (int i = 0; i < placements.size();) {
        plan.regions.append(group(buffer, placements, i, inputs.parts));
    }
    if (!applyResolutions(plan, resolutions)) {
        plan.error = tr("The selection changed. Review manual resolutions again.");
        return plan;
    }
    finishPlan(plan, buffer);
    return plan;
}

int recheckAdoption(const IntegrationReport& report, const ChangeRef& ref) {
    int found = -1;
    for (int i = 0; i < report.items.size(); ++i) {
        const auto& item = report.items.at(i);
        if (item.path != ref.path || item.source != ref.source || item.baseStart != ref.baseStart || item.baseCount != ref.baseCount) {
            continue;
        }
        auto fresh = changeRef(report, item);
        if (ref.versions.size() != fresh.versions.size()) {
            return -1;
        }
        fresh.versions[2] = ref.versions.at(2);
        fresh.destinationBlob = ref.destinationBlob;
        fresh.targetStart = ref.targetStart;
        fresh.targetCount = ref.targetCount;
        if (fresh != ref || found >= 0) {
            return -1;
        }
        found = i;
    }
    return found;
}

AdoptionReview reviewAdoption(const AdoptionInputs& inputs, const AdoptionPlan& plan, const QString& saved,
                              const IntegrationReport& report) {
    AdoptionReview result;
    result.exact = plan.preview == saved;
    const Lines expected(plan.preview);
    result.differences = diffHunks(expected.text, Lines(saved).text, kDiffLimit);
    int delta = 0;
    for (const auto& region : plan.regions) {
        const auto& edit = region.edit;
        const int start = edit.start + delta;
        if (region.manual && !result.exact) {
            const auto overlaps = [&](const DiffHunk& hunk) {
                const int from = expected.offsets.at(hunk.baseStart);
                const int to = expected.offsets.at(hunk.baseStart + hunk.baseCount);
                if (edit.after.isEmpty() && from == to) {
                    return from == start;
                }
                return from < start + edit.after.size() && to > start;
            };
            if (std::any_of(result.differences.cbegin(), result.differences.cend(), overlaps)) {
                result.manual.append(region.parts);
            }
        }
        if (!region.skipped && (region.manual || region.issue == Issue::Ready)) {
            delta += static_cast<int>(edit.after.size() - edit.before.size());
        }
        for (int i : region.parts) {
            const int index = recheckAdoption(report, inputs.parts.at(i).ref);
            const auto status = index >= 0 ? report.items.at(index).status : IntegrationStatus::Unknown;
            if (status == IntegrationStatus::Unknown) {
                result.unknown.append(i);
            } else if (status != IntegrationStatus::Same) {
                result.missing.append(i);
            }
        }
    }
    return result;
}

namespace {

bool plainPath(const QString& root, const QString& relative, bool destination) {
    if (root.isEmpty() || relative.isEmpty() || !QDir::isRelativePath(relative) || relative.contains(u':')
        || relative.contains(u'\\') || relative.contains(QChar::Null) || relative.contains(u'\n')
        || relative.contains(u'\r') || QDir::cleanPath(relative) != relative || root.startsWith("//")) {
        return false;
    }
    QString absolute = QDir(root).absolutePath();
    for (const auto& name : relative.split(u'/')) {
        if (name == "." || name == ".." || name.compare(".git", Qt::CaseInsensitive) == 0) {
            return false;
        }
        absolute += u'/' + name;
        const QFileInfo info(absolute);
        if (info.isSymLink() || info.isJunction()) {
            return false;
        }
    }
    const QFileInfo info(absolute);
    return info.isFile() && info.isReadable() && (!destination || info.isWritable()) && info.size() <= kAdoptionBytes
        && pathKey(info.canonicalFilePath()) == pathKey(absolute);
}

std::optional<QString> strictText(const QByteArray& bytes) {
    if (bytes.size() > kAdoptionBytes || !bytes.isValidUtf8() || bytes.contains('\0')) {
        return {};
    }
    QString text = QString::fromUtf8(bytes);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    return supported(text) ? std::optional(text) : std::nullopt;
}

using Token = std::shared_ptr<std::atomic_bool>;
using Blobs = QHash<QByteArray, QByteArray>;
using AdoptionBlobs = std::array<Blobs, 3>;

bool readSide(AdoptionFile& result, const CheckpointStore& store, const TreeChange& entry,
              const QByteArray& original, size_t side, const Blobs& blobs) {
    const bool destination = side == result.digests.size() - 1;
    if (!plainPath(store.git.root, entry.path, destination)) {
        return false;
    }
    QFile file(QDir(store.git.root).filePath(entry.path));
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const auto bytes = file.read(kAdoptionBytes + 1);
    const auto text = strictText(bytes);
    if (file.error() != QFile::NoError || !file.atEnd() || !text) {
        return false;
    }
    if (!blobs.contains(entry.newBlob) || strictText(blobs.value(entry.newBlob)) != text) {
        return false;
    }
    result.digests.at(side) = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    if (side == 0) {
        const auto base = strictText(blobs.value(original));
        if (!blobs.contains(original) || !base) {
            return false;
        }
        result.inputs.ancestor = *base;
        result.left = *text;
    } else if (destination) {
        if (bytes.contains("\r\n") && bytes.count('\n') != bytes.count("\r\n")) {
            return false;
        }
        result.path = file.fileName();
        result.inputs.saved = *text;
        result.encoding = detectEncoding(bytes);
        result.separator = bytes.contains("\r\n") ? "\r\n" : "\n";
    } else {
        result.right = *text;
    }
    return true;
}

bool readSides(AdoptionFile& result, const IntegrationCheck& check, int index, const TreeChange& source,
               const AdoptionBlobs& blobs, const Token& cancelled) {
    const auto& files = check.files.at(index);
    for (size_t side = 0; side < files.size(); ++side) {
        const auto& entry = files.at(side);
        const auto& store = check.versions.at(side).store;
        if (entry.path != source.path || entry.newMode != source.oldMode || entry.newBlob.isEmpty()
            || (cancelled && cancelled->load())
            || !readSide(result, store, entry, side == 0 ? source.oldBlob : QByteArray(), side, blobs.at(side))) {
            return false;
        }
    }
    return true;
}

bool validSource(const TreeChange& file) {
    return file.kind == TreeChange::Kind::Modified && file.path == file.oldPath && !file.binary
        && (file.newMode == "100644" || file.newMode == "100755") && file.oldMode == file.newMode && !file.oldBlob.isEmpty();
}

bool sameSegment(const OverlapSegment& a, const OverlapSegment& b) {
    const auto same = [](const OverlapRange& x, const OverlapRange& y) {
        return x.start == y.start && x.count == y.count && x.text == y.text;
    };
    return same(a.base, b.base) && same(a.left, b.left) && same(a.right, b.right);
}

struct AdoptionSource {
    int index = -1;
    TreeChange file;
    QList<AdoptionPart> parts;
};

AdoptionSource locate(const WorktreeComparison& comparison, const IntegrationCheck& check,
                      const QList<IntegrationSelection>& selected, const QList<ChangeRef>& refs) {
    AdoptionSource result;
    for (const auto& ref : refs) {
        const int index = matchingChange(check.report, ref);
        if (index < 0 || index >= check.files.size() || index >= selected.size() || !selected.at(index).segment) return {};
        const auto& selection = selected.at(index);
        const auto pair = comparison.rows.value(selection.row);
        const auto& source = selection.right ? pair.right : pair.left;
        if (pair.ambiguous || !source || !validSource(*source) || source->path != ref.path || source->newBlob != ref.sourceBlob
            || ref.source != check.report.roots.at(selection.right ? 1 : 0).path || ref.baseStart != selection.segment->base.start
            || ref.baseCount != selection.segment->base.count || (pair.left && !validSource(*pair.left))
            || (pair.right && !validSource(*pair.right))) return {};
        if (result.index < 0) {
            result.index = index;
            result.file = *source;
        } else if (source->path != result.file.path || source->oldBlob != result.file.oldBlob
                   || check.files.at(index) != check.files.at(result.index)) {
            return {};
        }
        result.parts.append(AdoptionPart{ref, selection.right, *selection.segment});
    }
    return result;
}

bool readable(const WorktreeComparison& comparison, const IntegrationCheck& check) {
    const auto& report = check.report;
    for (size_t side = 0; side < check.versions.size(); ++side) {
        if (pathKey(check.versions.at(side).store.git.root) != pathKey(report.roots.at(side).path)) return false;
    }
    return !comparison.base.isEmpty() && !comparison.incomplete && comparison.error.isEmpty() && check.error.isEmpty()
        && comparison.left.tree == report.leftTree && comparison.right.tree == report.rightTree
        && comparison.left.source == report.roots.front() && comparison.right.source == report.roots.at(1)
        && pathKey(report.destination) == pathKey(report.roots.back().path);
}

bool matches(const AdoptionFile& file) {
    const auto analysis = classifyOverlap(file.inputs.ancestor, file.left, file.right);
    for (const auto& part : file.inputs.parts) {
        if (std::none_of(analysis.segments.cbegin(), analysis.segments.cend(), [&](const auto& segment) {
                return sameSegment(part.segment, segment);
            })) {
            return false;
        }
    }
    return !file.inputs.parts.isEmpty();
}

AdoptionBlobs fetchBlobs(const IntegrationCheck& check, const QList<AdoptionSource>& sources, const Token& cancelled) {
    AdoptionBlobs blobs;
    for (size_t side = 0; side < blobs.size(); ++side) {
        QList<QByteArray> names;
        for (const auto& source : sources) {
            if (source.index < 0) continue;
            const auto& entry = check.files.at(source.index).at(side);
            names.append(entry.newBlob);
            if (!side) names.append(source.file.oldBlob);
        }
        auto store = check.versions.at(side).store;
        store.git.cancelled = cancelled;
        blobs.at(side) = readBlobs(store, names, kAdoptionBytes);
    }
    return blobs;
}

}  // namespace

QList<AdoptionFile> readAdoptionFiles(const WorktreeComparison& comparison, const IntegrationCheck& check,
                                      const QList<IntegrationSelection>& selected, const QList<QList<ChangeRef>>& groups,
                                      const Token& cancelled) {
    if (groups.isEmpty() || groups.size() > kAdoptionFiles || (cancelled && cancelled->load())) return {};
    qsizetype count = 0;
    for (const auto& refs : groups) {
        count += refs.size();
        if (count > kAdoptionChanges) return {};
    }
    AdoptionFile invalid;
    invalid.error = tr("A source changed. Refresh the worktree comparison.");
    if (!count || !readable(comparison, check)) return QList<AdoptionFile>(groups.size(), invalid);

    auto git = check.versions.back().store.git;
    git.cancelled = cancelled;
    invalid.error = tr("Use existing UTF-8 files with the same path, mode and ancestor. The destination must be writable.");
    QList<AdoptionFile> files(groups.size(), invalid);
    if (!runGitWorker(git, {"merge-base", "--is-ancestor", comparison.base, check.report.roots.back().head}).ok) return files;

    QList<AdoptionSource> sources;
    for (const auto& refs : groups) sources.append(locate(comparison, check, selected, refs));
    const auto blobs = fetchBlobs(check, sources, cancelled);
    for (int i = 0; i < sources.size(); ++i) {
        if (cancelled && cancelled->load()) return {};
        const auto& source = sources.at(i);
        if (source.index < 0) continue;
        AdoptionFile file;
        if (!readSides(file, check, source.index, source.file, blobs, cancelled)) continue;
        file.inputs.parts = source.parts;
        if (matches(file)) files[i] = std::move(file);
    }
    return files;
}

AdoptionFile readAdoptionFile(const WorktreeComparison& comparison, const IntegrationCheck& check,
                              const QList<IntegrationSelection>& selected, const QList<ChangeRef>& refs,
                              const Token& cancelled) {
    const auto files = readAdoptionFiles(comparison, check, selected, {refs}, cancelled);
    if (!files.isEmpty()) return files.first();
    AdoptionFile invalid;
    invalid.error = tr("A source changed. Refresh the worktree comparison.");
    return invalid;
}

}  // namespace je
