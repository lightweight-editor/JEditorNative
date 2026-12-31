#include "core/Review.h"

#include "core/Comparison.h"
#include "core/HandoffPackage.h"
#include "core/OwnEdits.h"
#include "core/ReviewComments.h"
#include "core/Settings.h"
#include "core/SpaceChanges.h"
#include "core/TextEncodings.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>
#include <QSettings>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {

namespace {

constexpr qint64 kMaxTextBytes = 1024 * 1024;
constexpr qint64 kMaxAllTextBytes = 64LL * 1024 * 1024;
constexpr int kMaxComparedFiles = 2000;
// 除第一份預覽外，最多保留 1 MiB 的 UTF-16 內容 / At most 1 MiB of UTF-16 storage beyond the first preview.
constexpr qsizetype kExtraPreviewUnits = 512 * 1024;
constexpr char kSeenFile[] = "/seen";

QString tr(const char* text) {
    return QCoreApplication::translate("Review", text);
}

QByteArray digest(std::initializer_list<QByteArrayView> parts) {
    QCryptographicHash hash(QCryptographicHash::Sha1);
    for (const QByteArrayView part : parts) {
        hash.addData(QByteArray::number(part.size()));
        hash.addData(":");
        hash.addData(part);
    }
    return hash.result();
}

ReviewHunk wholeFile(const TreeChange& change) {
    const QByteArray kind = QByteArray::number(static_cast<int>(change.kind));
    return {{}, digest({kind, change.path.toUtf8(), change.oldPath.toUtf8(), change.oldBlob, change.newBlob, change.oldMode, change.newMode})};
}

bool isText(const TreeChange& change) {
    return !change.binary && !change.isSubmodule() && !change.isLink();
}

QString fullPath(const CheckpointStore& store, const QString& path) {
    return QDir::cleanPath(store.git.root + u'/' + path);
}

/// 路徑上的資料夾可能被換成連到專案外的連結；Git 不會追蹤連結裡面的檔案，所以遇到連結就不寫
/// A folder on the way may have been replaced by a link that leaves the project. Git tracks nothing beyond a link, so a path
/// through one is never written.
bool isInsideProject(const CheckpointStore& store, const QString& path) {
    QString folder = store.git.root;
    const QStringList parts = path.split(u'/');
    for (const QString& part : parts.mid(0, parts.size() - 1)) {
        folder += u'/' + part;
        const QFileInfo info(folder);
        if (part.isEmpty() || part == QStringLiteral("..") || info.isSymLink() || info.isJunction()) {
            return false;
        }
    }
    return true;
}

QStringList commentSource(const CheckpointStore& store, const QString& path, qint64& left) {
    if (!store.isValid() || !handoffFormat::safePath(path) || !isInsideProject(store, path)) {
        return {};
    }
    QFile file(fullPath(store, path));
    const QFileInfo info(file);
    const qint64 limit = std::min(left, kMaxTextBytes);
    if (info.isSymLink() || !info.isFile() || info.size() > limit || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const auto bytes = file.read(limit + 1);
    left -= bytes.size();
    if (file.error() != QFile::NoError || !file.atEnd() || bytes.size() > limit) {
        return {};
    }
    return reviewText(bytes).split(u'\n');
}

std::optional<QByteArray> readFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const QByteArray bytes = file.readAll();
    return file.error() == QFile::NoError ? std::optional(bytes) : std::nullopt;
}

/// 沒有內容表示刪掉 / No content means deleting the file.
bool putFile(const CheckpointStore& store, const QString& path, const std::optional<QByteArray>& content) {
    const QString full = fullPath(store, path);
    if (!isInsideProject(store, path) || QFileInfo(full).isSymLink()) {
        return false;
    }
    if (!content) {
        return QFile::remove(full);
    }
    QSaveFile file(full);
    return QDir().mkpath(QFileInfo(full).path()) && file.open(QIODevice::WriteOnly) && file.write(*content) == content->size() && file.commit();
}

QSet<QByteArray> readSeen(const CheckpointStore& store) {
    QSet<QByteArray> seen;
    QFile file(store.folder + QLatin1StringView(kSeenFile));
    if (file.open(QIODevice::ReadOnly)) {
        for (const QByteArray& line : file.readAll().split('\n')) {
            if (!line.isEmpty()) {
                seen.insert(QByteArray::fromHex(line));
            }
        }
    }
    return seen;
}

/// 找出要比較的起點，寫進 review.from / Find where to compare from and put it in review.from.
void chooseBase(const CheckpointStore& store, Review& review, const QString& lastCommit) {
    const auto last = std::find_if(review.points.cbegin(), review.points.cend(), [](const Checkpoint& point) { return point.kind == Checkpoint::Kind::Reviewed; });
    switch (review.request.base) {
        case ReviewBase::Point:
            review.from = review.request.tree;
            return;
        case ReviewBase::ForkPoint:
            review.from = review.fork ? review.fork->tree : QString();
            break;
        case ReviewBase::LastReviewed:
            if (last != review.points.cend()) {
                review.reviewed = *last;
                review.from = last->tree;
            } else if (store.isLinkedWorktree()) {
                // 另一個工作樹通常是整個分支都還沒看，只比上次提交會漏掉已提交的 / In another worktree the whole branch is usually
                // new to the reader; starting from the last commit would leave out what is committed already.
                review.fork = forkPoint(store);
                review.from = review.fork ? review.fork->tree : QString();
            }
            break;
        case ReviewBase::LastCommit:
            break;
    }
    if (review.from.isEmpty()) {
        // 沒有 Git 就沒有提交，從最早的檢查點開始 / Without Git there is no commit, so start from the oldest checkpoint.
        review.from = !store.isPrivate ? lastCommit : review.points.isEmpty() ? review.to : review.points.last().tree;
    }
}

void findOwn(const CheckpointStore& store, const ReviewFile& file, const ReviewTexts& texts, QSet<QByteArray>& own) {
    const QList<OwnEdit> earlier = file.change.oldPath != file.change.path ? readOwnEdits(store, file.change.oldPath) : QList<OwnEdit>();
    const QList<OwnEdit> edits = earlier + readOwnEdits(store, file.change.path);
    if (edits.isEmpty()) {
        return;
    }
    for (const int index : ownChanges(texts.before, texts.after, ranges(file), edits)) {
        own.insert(file.hunks.at(index).id);
    }
}

void findSpace(const ReviewFile& file, const ReviewTexts& texts, QSet<QByteArray>& space) {
    const SpaceMeaning meaning = spaceMeaning(file.change.path);
    if (meaning == SpaceMeaning::Everything) {
        return;
    }
    const QStringList before = texts.before.split(u'\n');
    const QStringList after = texts.after.split(u'\n');
    for (const ReviewHunk& hunk : file.hunks) {
        if (isSpaceOnly(before, after, hunk.range, meaning)) {
            space.insert(hunk.id);
        }
    }
}

int uniqueLine(const ReviewComment& comment, const QStringList& after) {
    if (comment.deletedLine || comment.code.trimmed().isEmpty()) {
        return 0;
    }
    const QStringList block = comment.code.split(u'\n');
    int found = 0;
    for (qsizetype i = 0; i + block.size() <= after.size(); ++i) {
        if (std::equal(block.cbegin(), block.cend(), after.cbegin() + i)) {
            if (found) {
                return 0;
            }
            found = static_cast<int>(i) + 1;
        }
    }
    return found;
}

void recheck(Review& review, const ReviewFile& file, const ReviewTexts& texts, const QList<ReviewComment>& comments) {
    QStringList after;
    for (const ReviewComment& comment : comments) {
        if (!comment.handled || (comment.path != file.change.path && comment.path != file.change.oldPath)) {
            continue;
        }
        if (after.isEmpty() && texts.valid) {
            after = texts.after.split(u'\n');
        }
        const int line = uniqueLine(comment, after);
        // 相鄰一行也可能改變原意。找不到唯一位置時請人定位，不猜測。
        // An adjacent edit can change the meaning. Leave ambiguous locations for a person to find.
        const auto near = [line, &comment](const ReviewHunk& hunk) {
            const auto& range = hunk.range;
            return range.currentStart <= qint64(line) + comment.lines - 1 &&
                   range.currentStart + std::max(1, range.currentCount) >= line - 1;
        };
        if (!line || file.whole || std::any_of(file.hunks.cbegin(), file.hunks.cend(), near)) {
            review.reconsider.insert(comment.id, line);
        }
    }
}

void keepPreview(Review& review, const ReviewFile& file, const ReviewTexts& texts, qsizetype& unitsLeft) {
    if (file.whole || !texts.valid) {
        return;
    }
    if (review.firstPath.isEmpty() && std::any_of(file.hunks.cbegin(), file.hunks.cend(), [&review](const ReviewHunk& hunk) { return !review.isSeen(hunk.id, {}); })) {
        review.firstPath = file.change.path;
    } else {
        const qsizetype units = texts.before.capacity() + texts.after.capacity();
        if (units > unitsLeft) {
            return;
        }
        unitsLeft -= units;
    }
    review.previews.insert(file.change.path, texts);
}

void addHunks(const CheckpointStore& store, Review& review, const QList<ReviewComment>& comments) {
    QList<QByteArray> blobs;
    for (const ReviewFile& file : std::as_const(review.files)) {
        if (isText(file.change) && blobs.size() < 2 * kMaxComparedFiles) {
            blobs << file.change.oldBlob << file.change.newBlob;
        }
    }
    const QHash<QByteArray, QByteArray> contents = readBlobs(store, blobs, kMaxTextBytes);
    qint64 left = kMaxAllTextBytes;
    qsizetype previewUnits = kExtraPreviewUnits;
    QStringList gained;
    QHash<QString, QList<TestChanges::Lost>> lost;
    for (ReviewFile& file : review.files) {
        const TreeChange& change = file.change;
        const bool known = (change.oldBlob.isEmpty() || contents.contains(change.oldBlob)) && (change.newBlob.isEmpty() || contents.contains(change.newBlob));
        const QByteArray before = contents.value(change.oldBlob);
        const QByteArray after = contents.value(change.newBlob);
        left -= before.size() + after.size();
        ReviewTexts texts;
        if (isText(change) && known && left > 0) {
            texts = {reviewText(before), reviewText(after), true};
            file.hunks = reviewHunks(change.path, texts.before, texts.after);
        }
        file.hints = textHints(change.path, texts.before, texts.after, ranges(file));
        const TestChanges tests = testChanges(change.oldPath, change.path, texts.before, texts.after, ranges(file));
        gained += tests.gained;
        lost.insert(change.path, tests.lost);
        if (file.hunks.isEmpty()) {
            file.whole = true;
            file.hunks = {wholeFile(change)};
        } else {
            findOwn(store, file, texts, review.own);
            findSpace(file, texts, review.space);
        }
        recheck(review, file, texts, comments);
        keepPreview(review, file, texts, previewUnits);
    }
    for (ReviewFile& file : review.files) {
        file.hints += lostTestHints(lost.value(file.change.path), gained);
    }
}

QString staleMessage(const QString& path) {
    return tr("%1 has changed since this review was made. Refresh and look again.").arg(path);
}

/// 磁碟不分大小寫時，只改大小寫的改名前後是同一個檔案 / On a disk that ignores case, a rename of nothing but case leaves one file.
bool isSameFile(const QString& path, const QString& oldPath) {
    return path.compare(oldPath, Qt::CaseInsensitive) == 0 && QFileInfo::exists(path) && QFileInfo(path) == QFileInfo(oldPath);
}

/// 還原整個檔案；先核對兩個路徑，再開始寫 / Revert a whole file, checking both paths before writing either.
RevertResult revertWhole(const CheckpointStore& store, const TreeChange& change) {
    if (change.isSubmodule() || change.isLink()) {
        return {{}, tr("Submodules and links cannot be reverted here.")};
    }
    const QString path = fullPath(store, change.path);
    const QString oldPath = fullPath(store, change.oldPath);
    const bool moved = change.path != change.oldPath;
    const bool matches = change.newBlob.isEmpty() ? !QFileInfo::exists(path) : hashWorkingFile(store, change.path) == change.newBlob;
    const bool caseOnly = moved && isSameFile(path, oldPath);
    if (!matches || (moved && !caseOnly && QFileInfo::exists(oldPath))) {
        return {{}, staleMessage(change.path)};
    }
    // Git 在這種磁碟上看不出檔名的大小寫改回去了，名稱要在它的索引裡改；這裡只能還原內容
    // On such a disk Git does not see that the case of a name was changed back. The name has to change in its index, so only the content can be
    // reverted here.
    if (caseOnly && change.oldBlob == change.newBlob) {
        return {{}, tr("Only upper and lower case differ, and this disk treats both names as one file. To change the name back, run: %1")
                        .arg(QStringLiteral("git mv \"%1\" \"%2\"").arg(change.path, change.oldPath))};
    }
    const std::optional<QByteArray> current = readFile(path);
    std::optional<QByteArray> old;
    if (!change.oldBlob.isEmpty() && !(old = readWorkingContent(store, change.oldBlob, change.oldPath))) {
        return {{}, tr("The earlier content of %1 is no longer available.").arg(change.oldPath)};
    }
    RevertResult result;
    const auto put = [&store, &result](const QString& name, const std::optional<QByteArray>& before, const std::optional<QByteArray>& after) {
        if (!result.error.isEmpty()) {
            return;
        }
        if (!putFile(store, name, after)) {
            result.error = tr("%1 could not be written.").arg(name);
            return;
        }
        result.files.append({name, before, after});
    };
    put(caseOnly ? change.path : change.oldPath, moved && !caseOnly ? std::nullopt : current, old);
    if (moved && !caseOnly) {
        put(change.path, current, std::nullopt);
    }
    if (change.oldMode == "100755" && result.error.isEmpty()) {
        QFile file(oldPath);
        file.setPermissions(file.permissions() | QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther);
    }
    return result;
}

RevertResult revertPart(const CheckpointStore& store, const TreeChange& change, const QByteArray& id) {
    const std::optional<QByteArray> disk = readFile(fullPath(store, change.path));
    const QHash<QByteArray, QByteArray> contents = readBlobs(store, {change.oldBlob}, kMaxTextBytes);
    const auto reverted = disk && disk->size() <= kMaxTextBytes && contents.contains(change.oldBlob)
        ? withoutHunk(*disk, change.path, reviewText(contents.value(change.oldBlob)), id) : std::nullopt;
    if (!reverted) {
        return {{}, staleMessage(change.path)};
    }
    if (!putFile(store, change.path, *reverted)) {
        return {{}, tr("%1 could not be written.").arg(change.path)};
    }
    return {{{change.path, disk, *reverted}}, {}};
}

OwnEdit asOwnEdit(const RevertedFile& file) {
    return {reviewText(file.before.value_or(QByteArray())), reviewText(file.after.value_or(QByteArray())), OwnEdit::Kind::Reverted};
}

}  // namespace

QString reviewText(const QByteArray& bytes) {
    constexpr QChar kReturnSign(0x240D);
    constexpr QChar kNewlineSign(0x2424);
    QString text = decodeText(bytes, detectEncoding(bytes)).value_or(QString::fromUtf8(bytes));
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', kReturnSign).replace(QChar::ParagraphSeparator, kNewlineSign);
    return text;
}

QHash<int, int> locateReviewComments(const CheckpointStore& store, const QList<ReviewComment>& open) {
    QHash<QString, QList<const ReviewComment*>> byFile;
    for (const auto& comment : open) {
        byFile[comment.path].append(&comment);
    }
    // 每個路徑只讀一次，依意見的順序分配額度，一次只保留一個檔案。
    // Read each path once, in comment order for a predictable budget. Keep just one file in memory.
    QHash<int, int> locations;
    qint64 left = kMaxAllTextBytes;
    int files = 0;
    for (const auto& comment : open) {
        const auto group = byFile.take(comment.path);
        if (group.isEmpty()) {
            continue;
        }
        if (++files > kMaxComparedFiles || left <= 0) {
            break;
        }
        const auto lines = commentSource(store, comment.path, left);
        if (lines.isEmpty()) {
            continue;
        }
        for (const auto* item : group) {
            if (const auto line = locateComment(*item, lines)) {
                locations.insert(item->id, *line);
            }
        }
    }
    return locations;
}

SeenRule savedSeenRule() {
    const auto settings = openSettings();
    return {settings->value(QLatin1StringView(settings_keys::kReviewCountOwn), true).toBool(), settings->value(QLatin1StringView(settings_keys::kReviewIgnoreSpace), false).toBool()};
}

QList<DiffHunk> ranges(const ReviewFile& file) {
    QList<DiffHunk> result;
    for (const ReviewHunk& hunk : file.hunks) {
        if (!file.whole) {
            result.append(hunk.range);
        }
    }
    return result;
}

QList<ReviewHunk> reviewHunks(const QString& path, const QString& before, const QString& after) {
    const TextComparison comparison = compareText(before, after);
    QList<ReviewHunk> hunks;
    for (const DiffHunk& range : comparison.hunks) {
        const QByteArray old = comparison.left.mid(range.baseStart, range.baseCount).join(u'\n').toUtf8();
        const QByteArray current = comparison.right.mid(range.currentStart, range.currentCount).join(u'\n').toUtf8();
        hunks.append({range, digest({path.toUtf8(), old, current, QByteArray::number(range.baseStart),
                                    QByteArray::number(range.baseCount), QByteArray::number(range.currentCount)})});
    }
    return hunks;
}

std::optional<QByteArray> withoutHunk(const QByteArray& disk, const QString& path, const QString& before, const QByteArray& id) {
    const QString encoding = detectEncoding(disk);
    const std::optional<QString> text = decodeText(disk, encoding);
    // 解碼再編碼要一模一樣，才不會動到這一處以外的內容 / Decoding and encoding must round-trip, so nothing else changes.
    if (!text || encodeText(*text, encoding) != disk) {
        return std::nullopt;
    }
    const QList<ReviewHunk> hunks = reviewHunks(path, before, reviewText(disk));
    const auto found = std::find_if(hunks.cbegin(), hunks.cend(), [&id](const ReviewHunk& hunk) { return hunk.id == id; });
    if (found == hunks.cend()) {
        return std::nullopt;
    }
    QStringList lines = text->split(u'\n');
    const auto returns = std::count_if(lines.cbegin(), lines.cend(), [](const QString& line) { return line.endsWith(u'\r'); });
    const bool windows = returns * 2 > lines.size() - 1;
    const QStringList old = before.split(u'\n');
    const auto withEnding = [windows](const QString& line) { return windows && !line.endsWith(u'\r') ? line + u'\r' : line; };
    QStringList result = lines.mid(0, found->range.currentStart);
    const bool lastMoves = !result.isEmpty() && result.size() == lines.size();
    if (lastMoves) {
        result.last() = withEnding(result.last());
    }
    for (int i = 0; i < found->range.baseCount; ++i) {
        result.append(withEnding(old.at(found->range.baseStart + i)));
    }
    result += lines.mid(found->range.currentStart + found->range.currentCount);
    // 最後一行後面沒有換行，不能留下多出來的 \r / Nothing follows the last line, so it must not keep a stray \r.
    if (!result.isEmpty() && result.last().endsWith(u'\r') && !lines.last().endsWith(u'\r')) {
        result.last().chop(1);
    }
    return encodeText(result.join(u'\n'), encoding);
}

int scopeMatch(const QStringList& scope, const QString& path) {
    bool restricted = false;
    bool included = false;
    for (const QString& entry : scope) {
        const bool exclude = entry.startsWith(u'!');
        const QStringView rule = QStringView(entry).sliced(exclude ? 1 : 0);
        restricted |= !exclude;
        if (rule.endsWith(u'/') ? path.startsWith(rule) : path == rule) {
            if (exclude) {
                return -1;
            }
            included = true;
        }
    }
    return !restricted || included ? 1 : 0;
}

namespace {

void groupFiles(const CheckpointStore& store, Review& review, const QList<TreeChange>& full) {
    const auto& request = review.request;
    const bool incremental = !request.confirmedTree.isEmpty();
    QHash<QString, int> scopes;
    QSet<QString> previous;
    for (const TreeChange& change : full) {
        const int match = std::min(scopeMatch(request.scope, change.oldPath), scopeMatch(request.scope, change.path));
        review.outside += match <= 0;
        scopes.insert(change.path, match);
        scopes.insert(change.oldPath, match);
    }
    if (incremental) {
        const auto earlier = compareTrees(store, request.tree, request.confirmedTree, &review.error);
        if (!review.error.isEmpty()) {
            review.error = tr("The confirmed version is no longer available. Review the full handoff.");
            return;
        }
        for (const TreeChange& change : earlier) {
            previous << change.path << change.oldPath;
        }
        review.from = request.confirmedTree;
    }
    const auto changes = incremental ? compareTrees(store, review.from, review.to, &review.error) : full;
    if (!review.error.isEmpty()) {
        return;
    }
    for (const TreeChange& change : changes) {
        ReviewFile file{change, {}, false, {}};
        file.scope = scopes.value(change.path, scopes.value(change.oldPath, 1));
        if (incremental) {
            const bool again = previous.contains(change.oldPath) || previous.contains(change.path);
            const bool restored = !scopes.contains(change.path) && !scopes.contains(change.oldPath);
            file.progress = restored ? ReviewProgress::Restored : again ? ReviewProgress::Again : ReviewProgress::New;
        }
        review.files.append(file);
    }
    std::stable_sort(review.files.begin(), review.files.end(), [](const ReviewFile& a, const ReviewFile& b) {
        return a.progress != b.progress ? a.progress < b.progress : a.scope < b.scope;
    });
}

}  // namespace

Review readReview(const CheckpointStore& store, const ReviewRequest& request, const QList<ReviewComment>& comments) {
    Review review;
    review.request = request;
    review.points = checkpoints(store);
    const bool handoff = request.base == ReviewBase::Point && request.handoffTime.isValid();
    if (handoff && std::none_of(review.points.cbegin(), review.points.cend(), [&request](const Checkpoint& point) {
            return point.kind == Checkpoint::Kind::Handoff && point.tree == request.tree && point.time == request.handoffTime;
        })) {
        review.error = tr("This handoff checkpoint is no longer available. Choose another comparison.");
        return review;
    }
    review.seen = readSeen(store);
    // 先同時問好上次提交，不等快照 / Ask for the last commit meanwhile instead of after the snapshot.
    QFuture<QString> head = QtConcurrent::run([&store] { return store.isPrivate ? QString() : headTree(store); });
    review.to = snapshotTree(store, &review.error, &review.skippedFiles);
    const QString lastCommit = head.result();
    if (handoff && review.skippedFiles && review.error.isEmpty()) {
        review.error = tr("Some new files were skipped. The handoff comparison is incomplete.");
        return review;
    }
    if (review.to.isEmpty()) {
        return review;
    }
    if (request.base == ReviewBase::ForkPoint) {
        review.fork = forkPoint(store);
    }
    chooseBase(store, review, lastCommit);
    QList<TreeChange> changes = compareTrees(store, review.from, review.to, &review.error);
    if (!review.error.isEmpty() && review.reviewed) {
        // 使用者的倉庫清掉了舊內容，上次看完的樹讀不回來 / The user's repository dropped old contents, so that tree is gone.
        review.reviewed.reset();
        review.error.clear();
        review.from = lastCommit;
        changes = compareTrees(store, review.from, review.to, &review.error);
    }
    if (!review.error.isEmpty()) {
        return review;
    }
    if (handoff) {
        groupFiles(store, review, changes);
    } else {
        for (const TreeChange& change : std::as_const(changes)) {
            review.files.append({change, {}, false, {}});
        }
    }
    addHunks(store, review, comments);
    return review;
}

ReviewTexts readReviewTexts(const CheckpointStore& store, const TreeChange& change) {
    const QHash<QByteArray, QByteArray> contents = readBlobs(store, {change.oldBlob, change.newBlob}, kMaxTextBytes);
    ReviewTexts texts;
    texts.valid = isText(change) && (change.oldBlob.isEmpty() || contents.contains(change.oldBlob)) && (change.newBlob.isEmpty() || contents.contains(change.newBlob));
    texts.before = reviewText(contents.value(change.oldBlob));
    texts.after = reviewText(contents.value(change.newBlob));
    return texts;
}

bool saveSeen(const CheckpointStore& store, const QSet<QByteArray>& seen) {
    QSaveFile file(store.folder + QLatin1StringView(kSeenFile));
    QByteArray lines;
    for (const QByteArray& id : seen) {
        lines += id.toHex() + '\n';
    }
    return file.open(QIODevice::WriteOnly) && file.write(lines) == lines.size() && file.commit();
}

void recordSeenTexts(const CheckpointStore& store, const TreeChange& change, ReviewTexts texts, const QSet<QByteArray>& seen) {
    if (!texts.valid) {
        texts = readReviewTexts(store, change);
    }
    QList<DiffHunk> known;
    for (const ReviewHunk& hunk : texts.valid ? reviewHunks(change.path, texts.before, texts.after) : QList<ReviewHunk>()) {
        if (seen.contains(hunk.id)) {
            known.append(hunk.range);
        }
    }
    recordOwnEdit(store, change.path, {withoutChanges(texts.before, texts.after, known), texts.after, OwnEdit::Kind::Seen});
}

std::optional<Checkpoint> finishReview(const CheckpointStore& store, const QString& tree) {
    const std::optional<Checkpoint> point = recordCheckpoint(store, tree, Checkpoint::Kind::Reviewed);
    if (point) {
        saveSeen(store, {});
        clearOwnEdits(store);
    }
    return point;
}

RevertResult revertReviewed(const CheckpointStore& store, const ReviewFile& file, const QByteArray& id) {
    QString error;
    const QString tree = snapshotTree(store, &error);
    if (tree.isEmpty() || !recordCheckpoint(store, tree, Checkpoint::Kind::BeforeRevert, file.change.path)) {
        return {{}, error.isEmpty() ? tr("The checkpoint before the revert could not be saved.") : error};
    }
    const bool wholeFile = file.whole || file.change.kind != TreeChange::Kind::Modified;
    const RevertResult result = wholeFile ? revertWhole(store, file.change) : revertPart(store, file.change, id);
    for (const RevertedFile& reverted : result.files) {
        recordOwnEdit(store, reverted.path, asOwnEdit(reverted));
    }
    return result;
}

QString undoRevert(const CheckpointStore& store, const QList<RevertedFile>& files) {
    for (const RevertedFile& file : files) {
        const QString path = fullPath(store, file.path);
        if (file.after ? readFile(path) != file.after : QFileInfo::exists(path)) {
            return tr("%1 has changed since the revert, so it was left alone.").arg(file.path);
        }
    }
    for (const RevertedFile& file : files) {
        if (!putFile(store, file.path, file.before)) {
            return tr("%1 could not be written.").arg(file.path);
        }
        dropRevert(store, file.path, asOwnEdit(file));
    }
    return {};
}

}  // namespace je
