#include "core/Checkpoints.h"

#include "core/LspTypes.h"
#include "core/OwnEdits.h"
#include "core/Settings.h"
#include "core/SharedDirectory.h"
#include "core/WorkerPools.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLockFile>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimeZone>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kHashLength = 16;
constexpr int kRepositoryWaitMs = 5000;
constexpr qint64 kMaxNewFileBytes = 4LL * 1024 * 1024;
constexpr int kMaxNewFiles = 20000;
constexpr int kMaxCheckpoints = 200;
constexpr qsizetype kMaxLabelChars = 80;
/// 標籤編碼後放在檔名裡，中文一個字要三個位元組，檔名最多 255 個字元
/// The label is encoded into a file name of at most 255 characters, and a Chinese character takes three bytes.
constexpr qsizetype kMaxLabelBytes = 120;
constexpr int kMaxListBytes = 64 * 1024 * 1024;
/// 剛寫好、樹還沒記下的物件不能清掉 / Objects just written, whose tree is not recorded yet, must survive cleaning.
constexpr qint64 kFreshSeconds = 3600;
constexpr qint64 kMaxNewBytes = 256LL * 1024 * 1024;
constexpr qint64 kMaxBatchBytes = 32LL * 1024 * 1024;
constexpr int kMaxOutputBytes = 64 * 1024 * 1024;
// 自動檢查點：最後一次修改後等一下；連續修改時至少隔一分鐘，而且花費的時間不超過二十分之一
// Automatic checkpoints wait a moment after the last change. During a long run they are at least a minute apart and take
// no more than a twentieth of the time.
constexpr int kSettleMs = 5000;
constexpr qint64 kMinimumGapMs = 60000;
constexpr qint64 kCostShare = 20;

QString tr(const char* text) {
    return QCoreApplication::translate("Checkpoints", text);
}

void setError(QString* error, const QString& text) {
    if (error != nullptr) {
        *error = text;
    }
}

/// GIT_ALTERNATE_OBJECT_DIRECTORIES 的一項；路徑含分隔字元時要加引號 / One entry of that list, quoted when it holds the separator.
QString alternateEntry(const QString& path) {
    if (!path.contains(QDir::listSeparator()) && !path.startsWith(u'"')) {
        return path;
    }
    QString escaped = path;
    escaped.replace(u'\\', QStringLiteral("\\\\")).replace(u'"', QStringLiteral("\\\""));
    return u'"' + escaped + u'"';
}

QString resolved(const QString& root, const QByteArray& path) {
    return QDir::cleanPath(QDir(root).absoluteFilePath(QString::fromUtf8(path).trimmed()));
}

bool preparePrivateRepository(CheckpointStore& store, QString* error) {
    const QString gitDir = store.folder + QStringLiteral("/repository");
    store.isPrivate = true;
    store.git.gitDir = gitDir;
    store.git.environment.insert(QStringLiteral("GIT_DIR"), gitDir);
    store.git.environment.insert(QStringLiteral("GIT_WORK_TREE"), store.git.root);
    store.index = gitDir + QStringLiteral("/index");
    // 兩個用戶端可能同時開啟專案。Git 建立 HEAD 時，後面的組態還沒寫完。
    // First opens can race across processes. Git creates HEAD before the local settings are written.
    QLockFile lock(gitDir + QStringLiteral(".lock"));
    if (!lock.tryLock(kRepositoryWaitMs)) {
        setError(error, tr("The checkpoint folder is not available."));
        return false;
    }
    if (!QFileInfo::exists(gitDir + QStringLiteral("/HEAD"))) {
        for (const QStringList& arguments : {QStringList{"init", "--quiet"}, QStringList{"config", "core.autocrlf", "false"},
                                             QStringList{"config", "core.longpaths", "true"}}) {
            const GitOutput result = runGitWorker(store.git, arguments);
            if (!result.ok) {
                setError(error, result.error);
                return false;
            }
        }
    }
    // 沒有 .gitignore 可看，略過和檔案索引相同的資料夾 / With no .gitignore to go by, skip the folders the file index skips.
    QSaveFile exclude(gitDir + QStringLiteral("/info/exclude"));
    QDir().mkpath(QFileInfo(exclude.fileName()).path());
    static constexpr char kIgnored[] = ".git/\n.hg/\n.svn/\n.venv/\nvenv/\nenv/\nnode_modules/\n__pycache__/\n.mypy_cache/\n"
                                       ".pytest_cache/\n.ruff_cache/\n.tox/\n.nox/\n.idea/\n.vs/\n.vscode/\nbuild/\ndist/\n.eggs/\n.cache/\n*.egg-info/\n";
    if (exclude.open(QIODevice::WriteOnly)) {
        exclude.write(kIgnored);
        exclude.commit();
    }
    return true;
}

/// 專案在 Git 倉庫裡就用它，否則回傳 false / Use the Git repository the project is in; false when there is none.
bool useExistingRepository(CheckpointStore& store) {
    const GitOutput found = runGitWorker(store.git, {"rev-parse", "--show-cdup", "--absolute-git-dir", "--git-path", "objects", "--git-path", "index"});
    const QList<QByteArray> lines = found.data.split('\n');
    if (!found.ok || lines.size() < 4) {
        return false;
    }
    const QString folder = store.git.root;
    // 從專案路徑往上走，路徑的寫法才和編輯器裡的一致 / Walk up from the project's own path so its spelling stays the editor's.
    store.git.root = resolved(folder, lines[0].trimmed().isEmpty() ? QByteArray(".") : lines[0]);
    store.git.gitDir = resolved(folder, lines[1]);
    store.index = resolved(folder, lines[3]);
    store.git.environment.insert(QStringLiteral("GIT_ALTERNATE_OBJECT_DIRECTORIES"), alternateEntry(resolved(folder, lines[2])));
    return true;
}

/// 沒被忽略、又不太大的新檔案，以 NUL 分隔 / New files that are neither ignored nor too large, separated by NUL.
QByteArray newFiles(const GitContext& git, QString* error, bool* incomplete) {
    const GitOutput listed = runGitWorker(git, {"ls-files", "--others", "--exclude-standard", "-z"}, {}, kMaxListBytes);
    if (!listed.ok) {
        setError(error, listed.error);
        return {};
    }
    QByteArray result;
    int count = 0;
    qint64 bytes = 0;
    const QDir root(git.root);
    for (const QByteArray& name : listed.data.split('\0')) {
        // 結尾是斜線的是裡面另一個倉庫 / A trailing slash means another repository inside this one.
        if (name.isEmpty() || name.endsWith('/')) {
            continue;
        }
        const qint64 size = QFileInfo(root.filePath(QString::fromUtf8(name))).size();
        if (count >= kMaxNewFiles || size > kMaxNewFileBytes || bytes + size > kMaxNewBytes) {
            if (incomplete) {
                *incomplete = true;
            }
            if (count >= kMaxNewFiles) {
                break;
            }
            continue;
        }
        bytes += size;
        result += name + '\0';
        ++count;
    }
    return result;
}

QString pointsFolder(const CheckpointStore& store) {
    return store.folder + QStringLiteral("/points");
}

char kindLetter(Checkpoint::Kind kind) {
    if (kind == Checkpoint::Kind::Handoff) {
        return 'h';
    }
    return kind == Checkpoint::Kind::Reviewed ? 'r' : kind == Checkpoint::Kind::BeforeRevert ? 'b' : 'a';
}

// 檔名：<UTC 毫秒>-<種類>-<樹>[-<標籤 base64url>]，檔案是空的，所以不需要索引檔
// File name: <UTC milliseconds>-<kind>-<tree>[-<label base64url>]. The files are empty, so no index file is needed.
constexpr auto kLabelEncoding = QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals;

std::optional<Checkpoint> parsePoint(const QString& name) {
    const qsizetype kindAt = name.indexOf(u'-') + 1;
    const qsizetype treeAt = name.indexOf(u'-', kindAt) + 1;
    if (kindAt <= 1 || treeAt != kindAt + 2) {
        return std::nullopt;
    }
    const qsizetype labelAt = name.indexOf(u'-', treeAt) + 1;
    Checkpoint point;
    point.time = QDateTime::fromMSecsSinceEpoch(name.left(kindAt - 1).toLongLong(), QTimeZone::UTC);
    const QChar letter = name[kindAt];
    if (letter == u'h') {
        point.kind = Checkpoint::Kind::Handoff;
    } else if (letter == u'r') {
        point.kind = Checkpoint::Kind::Reviewed;
    } else if (letter == u'b') {
        point.kind = Checkpoint::Kind::BeforeRevert;
    }
    point.tree = labelAt > 0 ? name.mid(treeAt, labelAt - 1 - treeAt) : name.mid(treeAt);
    if (labelAt > 0) {
        point.label = QString::fromUtf8(QByteArray::fromBase64(name.mid(labelAt).toLatin1(), kLabelEncoding));
    }
    return point.tree.isEmpty() ? std::nullopt : std::optional(point);
}

QString pointName(const Checkpoint& point) {
    QString name = QStringLiteral("%1-%2-%3").arg(point.time.toMSecsSinceEpoch()).arg(QLatin1Char(kindLetter(point.kind))).arg(point.tree);
    if (!point.label.isEmpty()) {
        name += u'-' + QString::fromLatin1(point.label.toUtf8().toBase64(kLabelEncoding));
    }
    return name;
}

QString pointLabel(const QString& text) {
    QString label = text.simplified().left(kMaxLabelChars);
    while (label.toUtf8().size() > kMaxLabelBytes) {
        label.chop(1);
    }
    // 不留下半個字 / No half of a character is left behind.
    if (!label.isEmpty() && label.back().isHighSurrogate()) {
        label.chop(1);
    }
    return label;
}

QString objectsFolder(const CheckpointStore& store) {
    return store.isPrivate ? store.git.gitDir + QStringLiteral("/objects") : store.folder + QStringLiteral("/objects");
}

/// 檢查點用到的所有物件；讀不到的樹（使用者的倉庫已清掉它的內容）不算。沒能問完時沒有值，這時不能清掉任何東西
/// Every object the checkpoints use. A tree that can no longer be read, because the user's repository dropped its contents, does not count.
/// There is no value when not every tree could be asked about, and then nothing may be swept.
std::optional<QSet<QByteArray>> usedObjects(const CheckpointStore& store, const QList<Checkpoint>& points) {
    QSet<QByteArray> used;
    for (const Checkpoint& point : points) {
        const QByteArray tree = point.tree.toLatin1();
        if (used.contains(tree)) {
            continue;
        }
        used.insert(tree);
        const GitOutput listed = runGitWorker(store.git, {"ls-tree", "-r", "-t", "-z", "--full-tree", point.tree}, {}, kMaxListBytes);
        if (!listed.exited) {
            return std::nullopt;
        }
        for (const QByteArray& entry : listed.data.split('\0')) {
            const QList<QByteArray> fields = entry.left(entry.indexOf('\t')).split(' ');
            if (fields.size() == 3) {
                used.insert(fields[2]);
            }
        }
    }
    return used;
}

bool sweepObjects(const CheckpointStore& store, const QList<Checkpoint>& points, const QDateTime& now) {
    const std::optional<QSet<QByteArray>> used = usedObjects(store, points);
    if (!used) {
        return false;
    }
    constexpr int kFanOut = 2;
    QDirIterator files(objectsFolder(store), QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        const QFileInfo file = files.nextFileInfo();
        const QString folder = file.dir().dirName();
        if (folder.size() == kFanOut && !used->contains((folder + file.fileName()).toLatin1())
            && file.lastModified(QTimeZone::UTC).secsTo(now) > kFreshSeconds) {
            // git 把物件設成唯讀，Windows 上要先解除 / git makes objects read-only, which Windows refuses to delete.
            QFile object(file.absoluteFilePath());
            object.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
            object.remove();
        }
    }
    return true;
}

qint64 folderBytes(const QString& folder) {
    qint64 total = 0;
    QDirIterator files(folder, QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        total += files.nextFileInfo().size();
    }
    return total;
}

TreeChange parseRaw(const QList<QByteArray>& records, qsizetype& at) {
    const QList<QByteArray> fields = records[at].mid(1).split(' ');
    TreeChange change;
    if (fields.size() < 5) {
        ++at;
        return change;
    }
    const char status = fields[4].isEmpty() ? 'M' : fields[4][0];
    const bool twoPaths = status == 'R' || status == 'C';
    change.kind = status == 'A' ? TreeChange::Kind::Added : status == 'D' ? TreeChange::Kind::Deleted
                  : status == 'R' ? TreeChange::Kind::Renamed : TreeChange::Kind::Modified;
    change.oldMode = fields[0];
    change.newMode = fields[1];
    change.oldBlob = change.kind == TreeChange::Kind::Added ? QByteArray() : fields[2];
    change.newBlob = change.kind == TreeChange::Kind::Deleted ? QByteArray() : fields[3];
    change.oldPath = QString::fromUtf8(records.value(at + 1));
    change.path = twoPaths ? QString::fromUtf8(records.value(at + 2)) : change.oldPath;
    at += twoPaths ? 3 : 2;
    return change;
}

/// `git diff-tree --raw --numstat -z`：先是所有 raw，再是所有 numstat，順序相同
/// First every raw record, then every numstat record, in the same order.
QList<TreeChange> parseTreeChanges(const QByteArray& output) {
    const QList<QByteArray> records = output.split('\0');
    QList<TreeChange> changes;
    qsizetype at = 0;
    while (at < records.size() && records[at].startsWith(':')) {
        changes.append(parseRaw(records, at));
    }
    for (qsizetype i = 0; at < records.size() && i < changes.size(); ++i) {
        const QList<QByteArray> fields = records[at].split('\t');
        if (fields.size() < 3) {
            break;
        }
        changes[i].binary = fields[0] == "-";
        changes[i].added = fields[0].toInt();
        changes[i].removed = fields[1].toInt();
        at += fields[2].isEmpty() ? 3 : 1;
    }
    changes.removeIf([](const TreeChange& change) { return change.path.isEmpty(); });
    return changes;
}

QThreadPool* checkpointPool() {
    // 視窗已取消舊查詢，留下 keep 排好的本機寫入 / Closed windows cancel stale reads, leaving the local writes queued by keep.
    static QThreadPool* pool = createWorkerPool(1, QThread::LowPriority, PendingWork::Finish);
    return pool;
}

}  // namespace

bool CheckpointStore::isLinkedWorktree() const {
    return !isPrivate && QFileInfo::exists(git.gitDir + QStringLiteral("/commondir"));
}

CheckpointStore openCheckpointStore(const GitContext& git, const QString& parentFolder, QString* error) {
    CheckpointStore store;
    store.git = git;
    // 沒有這個設定的 git 命令不會在取消時停下；自己的索引不需要和別人搶鎖
    // Without this the worker does not stop git on cancellation; our own index competes for no lock.
    store.git.environment.insert(QStringLiteral("GIT_OPTIONAL_LOCKS"), QStringLiteral("0"));
    store.git.environment.insert(QStringLiteral("GIT_LITERAL_PATHSPECS"), QStringLiteral("1"));
    const bool existing = useExistingRepository(store);
    const QByteArray digest = QCryptographicHash::hash(pathKey(store.git.root).toUtf8(), QCryptographicHash::Sha256);
    store.folder = QDir(parentFolder).filePath(QString::fromLatin1(digest.toHex().left(kHashLength)));
    if (!ensureSharedDirectory(pointsFolder(store)) || (existing && !ensureSharedDirectory(objectsFolder(store)))) {
        setError(error, tr("The checkpoint folder could not be created."));
        return {};
    }
    if (existing) {
        store.git.environment.insert(QStringLiteral("GIT_OBJECT_DIRECTORY"), objectsFolder(store));
        return store;
    }
    return preparePrivateRepository(store, error) ? store : CheckpointStore();
}

/// 只在這裡用的 Git 設定：不執行使用者的 hook，不在倉庫裡寫共用索引、LFS 物件或監看程式的資料
/// Git settings used only here: run no hooks, and write no shared index, LFS object or monitor data into the repository.
QStringList isolation(const CheckpointStore& store, const QString& work) {
    return {"-c", "core.safecrlf=false", "-c", "advice.addEmbeddedRepo=false", "-c", "core.splitIndex=false", "-c", "core.fsmonitor=false",
            "-c", "core.hooksPath=" + store.folder + "/no-hooks", "-c", "lfs.storage=" + work + "/lfs"};
}

/// 複製索引，連修改時間一起。檔案和索引在同一刻寫入時，Git 才知道要比對內容；很多 Linux 上的 Git 只看到秒，
/// 副本的時間若是現在，同一秒內大小沒變的修改就會漏掉。
/// Copies the index together with its time. That time tells Git to compare the content of files written at the same moment as the index.
/// Git on many Linux systems sees whole seconds only, so with a copy dated now, a change within that second that keeps the size is missed.
bool copyIndex(const QString& from, const QString& to) {
    const QDateTime written = QFileInfo(from).lastModified();
    if (!QFile::copy(from, to)) {
        return false;
    }
    QFile copy(to);
    return copy.open(QIODevice::ReadWrite) && copy.setFileTime(written, QFileDevice::FileModificationTime);
}

QString snapshotTree(const CheckpointStore& store, QString* error, bool* incomplete) {
    if (incomplete) {
        *incomplete = false;
    }
    const QTemporaryDir work(store.folder + QStringLiteral("/work-XXXXXX"));
    const QString index = work.filePath(QStringLiteral("index"));
    if (!work.isValid() || (QFileInfo::exists(store.index) && !copyIndex(store.index, index))) {
        setError(error, tr("The Git index could not be copied."));
        return {};
    }
    // 找新檔案時讀原本的索引，才能和更新同時進行：在 Windows 上啟動一次 git 就要幾十毫秒
    // Looking for new files reads the original index, so it can run beside the update: starting git costs tens of
    // milliseconds on Windows.
    QString listError;
    QFuture<QByteArray> added = QtConcurrent::run([&store, &listError, incomplete] {
        GitContext original = store.git;
        original.environment.insert(QStringLiteral("GIT_INDEX_FILE"), store.index);
        return newFiles(original, &listError, incomplete);
    });
    GitContext git = store.git;
    git.environment.insert(QStringLiteral("GIT_INDEX_FILE"), index);
    const QStringList quiet = isolation(store, work.path());
    const GitOutput updated = runGitWorker(git, quiet + QStringList{"add", "--update"});
    const QByteArray names = added.result();
    if (!updated.ok || !listError.isEmpty()) {
        setError(error, updated.ok ? listError : updated.error);
        return {};
    }
    // 讀不到的檔案（被別的程式鎖住）略過，其餘照記 / A file that cannot be read, locked by another program say, is skipped.
    if (!names.isEmpty()) {
        const auto result = runGitWorker(git, quiet + QStringList{"add", "--ignore-errors", "--pathspec-from-file=-", "--pathspec-file-nul"}, names);
        if (!result.ok && incomplete) {
            *incomplete = true;
        }
    }
    const GitOutput tree = runGitWorker(git, quiet + QStringList{"write-tree"});
    if (!tree.ok) {
        setError(error, tree.error);
        return {};
    }
    if (store.isPrivate) {
        // 下次只需要重算有變動的檔案 / Next time only changed files are read again.
        QFile::remove(store.index);
        QFile::rename(index, store.index);
    }
    return QString::fromLatin1(tree.data.trimmed());
}

QList<Checkpoint> checkpoints(const CheckpointStore& store) {
    QList<Checkpoint> points;
    for (const QString& name : QDir(pointsFolder(store)).entryList(QDir::Files)) {
        if (const auto point = parsePoint(name)) {
            points.append(*point);
        }
    }
    std::sort(points.begin(), points.end(), [](const Checkpoint& a, const Checkpoint& b) { return a.time > b.time; });
    return points;
}

std::optional<Checkpoint> recordCheckpoint(const CheckpointStore& store, const QString& tree, Checkpoint::Kind kind,
                                           const QString& label, const QDateTime& time) {
    const QList<Checkpoint> existing = checkpoints(store);
    if (tree.isEmpty()) {
        return std::nullopt;
    }
    if (kind == Checkpoint::Kind::Automatic && !existing.isEmpty() && existing.first().tree == tree) {
        return existing.first();
    }
    // 同一毫秒的第二個往後挪，順序才明確 / A second one in the same millisecond moves on, so the order is clear.
    qint64 stamp = time.toMSecsSinceEpoch();
    if (!existing.isEmpty()) {
        stamp = std::max(stamp, existing.first().time.toMSecsSinceEpoch() + 1);
    }
    const Checkpoint point{tree, QDateTime::fromMSecsSinceEpoch(stamp, QTimeZone::UTC), kind, pointLabel(label)};
    QFile file(QDir(pointsFolder(store)).filePath(pointName(point)));
    return file.open(QIODevice::WriteOnly) ? std::optional(point) : std::nullopt;
}

void pruneCheckpoints(const CheckpointStore& store, int maxDays, qint64 maxBytes, const QDateTime& now) {
    QList<Checkpoint> points = checkpoints(store);
    const auto reviewed = std::find_if(points.cbegin(), points.cend(), [](const Checkpoint& point) { return point.kind == Checkpoint::Kind::Reviewed; });
    const std::optional<Checkpoint> keep = reviewed == points.cend() ? std::nullopt : std::optional(*reviewed);
    const auto drop = [&store, &points, &keep](const auto& condition) {
        qsizetype index = 0;
        points.removeIf([&](const Checkpoint& point) {
            return point != keep && condition(point, index++) && QFile::remove(QDir(pointsFolder(store)).filePath(pointName(point)));
        });
    };
    drop([&](const Checkpoint& point, qsizetype index) { return point.time.daysTo(now) > maxDays || index >= kMaxCheckpoints; });
    // 換專案或關視窗會取消問到一半的 git；沒問完就留到下次再清 / Switching the project or closing the window cancels git half way. Then the
    // sweep waits for the next time.
    if (!sweepObjects(store, points, now)) {
        return;
    }
    // 還是太大就反覆丟掉較舊的一半 / Still too large: drop the older half, again and again.
    while (points.size() > 1 && folderBytes(objectsFolder(store)) > maxBytes && !(store.git.cancelled && store.git.cancelled->load())) {
        const qsizetype half = points.size() / 2;
        const qsizetype before = points.size();
        drop([half](const Checkpoint&, qsizetype index) { return index >= half; });
        if (!sweepObjects(store, points, now.addSecs(kFreshSeconds + 1)) || points.size() == before) {
            break;
        }
    }
}

QList<TreeChange> compareTrees(const CheckpointStore& store, const QString& from, const QString& to, QString* error) {
    if (from == to) {
        return {};
    }
    const GitOutput result = runGitWorker(store.git, {"diff-tree", "-r", "-z", "-M", "--raw", "--numstat", "--no-ext-diff", from, to}, {}, kMaxListBytes);
    if (!result.ok) {
        setError(error, result.error);
        return {};
    }
    return parseTreeChanges(result.data);
}

namespace {

using BlobContents = QHash<QByteArray, QByteArray>;

void collectBlobs(const QByteArray& output, qint64 limit, BlobContents& contents) {
    for (qsizetype at = 0; at < output.size();) {
        const qsizetype line = output.indexOf('\n', at);
        if (line < 0) break;
        const auto fields = output.mid(at, line - at).split(' ');
        at = line + 1;
        if (fields.size() == 2 && fields.last() == "missing") continue;
        if (fields.size() != 3) break;
        bool known = false;
        const auto size = fields.last().toLongLong(&known);
        if (!known || size < 0 || size >= output.size() - at || output.at(at + size) != '\n') break;
        if (fields.at(1) == "blob" && size <= limit) {
            contents.insert(fields.first(), output.mid(at, size));
        }
        at += size + 1;
    }
}

BlobContents readBySize(const GitContext& git, const QByteArray& names, qint64 limit, QSet<QByteArray>* oversized) {
    BlobContents contents;
    const auto sizes = runGitWorker(git, {"cat-file", "--batch-check"}, names, kMaxListBytes);
    if (!sizes.ok) return {};
    QByteArray batch;
    qint64 batchBytes = 0;
    const auto flush = [&] {
        if (batch.isEmpty()) return;
        const auto result = runGitWorker(git, {"cat-file", "--batch"}, batch, kMaxOutputBytes);
        if (result.ok) collectBlobs(result.data, limit, contents);
        batch.clear();
        batchBytes = 0;
    };
    for (const auto& line : sizes.data.split('\n')) {
        const auto fields = line.split(' ');
        if (fields.size() != 3 || fields.at(1) != "blob") continue;
        bool known = false;
        const auto size = fields.last().toLongLong(&known);
        if (!known || size < 0) continue;
        if (size > limit) {
            if (oversized) oversized->insert(fields.first());
            continue;
        }
        if (batchBytes + size > kMaxBatchBytes) flush();
        batch += fields.first() + '\n';
        batchBytes += size;
    }
    flush();
    return contents;
}

}  // namespace

QHash<QByteArray, QByteArray> readBlobs(const CheckpointStore& store, const QList<QByteArray>& blobs, qint64 maxBlobBytes,
                                       QSet<QByteArray>* oversized) {
    if (oversized) oversized->clear();
    const QSet<QByteArray> unique(blobs.cbegin(), blobs.cend());
    QByteArray names;
    for (const auto& blob : unique) {
        if (!blob.isEmpty() && !blob.contains('\n') && !blob.contains('\0')) names += blob + '\n';
    }
    if (names.isEmpty()) return {};
    if (!oversized) {
        const auto all = runGitWorker(store.git, {"cat-file", "--batch"}, names, static_cast<int>(kMaxBatchBytes));
        if (all.ok) {
            BlobContents contents;
            collectBlobs(all.data, maxBlobBytes, contents);
            return contents;
        }
    }
    return readBySize(store.git, names, maxBlobBytes, oversized);
}

std::optional<QByteArray> readWorkingContent(const CheckpointStore& store, const QByteArray& blob, const QString& path) {
    const GitOutput result = runGitWorker(store.git, {"cat-file", "--filters", "--path=" + path, QString::fromLatin1(blob)}, {}, kMaxOutputBytes);
    return result.ok ? std::optional(result.data) : std::nullopt;
}

QByteArray hashWorkingFile(const CheckpointStore& store, const QString& path) {
    const QTemporaryDir work(store.folder + QStringLiteral("/work-XXXXXX"));
    const GitOutput result = runGitWorker(store.git, isolation(store, work.path()) + QStringList{"hash-object", "--", path});
    return result.ok ? result.data.trimmed() : QByteArray();
}

QString headTree(const CheckpointStore& store) {
    const GitOutput head = runGitWorker(store.git, {"rev-parse", "--verify", "--quiet", "HEAD^{tree}"});
    if (head.ok) {
        return QString::fromLatin1(head.data.trimmed());
    }
    return QString::fromLatin1(runGitWorker(store.git, {"mktree"}).data.trimmed());
}

GitContext checkpointContext(const QString& folder) {
    GitContext git{gitExecutable(), folder, {}, QProcessEnvironment::systemEnvironment(), std::make_shared<std::atomic_bool>(false)};
    git.environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    return git;
}

std::optional<ForkPoint> forkPoint(const CheckpointStore& store) {
    if (store.isPrivate) {
        return std::nullopt;
    }
    // 一次問完所有候選分支，存在的才算分岔點 / Ask about every candidate at once and look for a fork only from those that exist.
    const GitOutput refs = runGitWorker(store.git, {"for-each-ref", "--format=%(refname:short)%09%(HEAD)%09%(symref:short)", "refs/heads",
                                                    "refs/remotes/origin/HEAD", "refs/remotes/origin/main", "refs/remotes/origin/master"});
    QStringList names;
    QString current;
    QString preferred;
    for (const QString& line : QString::fromUtf8(refs.data).split(u'\n', Qt::SkipEmptyParts)) {
        const QStringList fields = line.split(u'\t');
        if (fields.value(1) == QStringLiteral("*")) {
            current = fields[0];
        }
        if (fields.value(2).isEmpty()) {
            names.append(fields[0]);
        } else {
            preferred = fields[2];
        }
    }
    for (const QString& branch : {preferred, QStringLiteral("main"), QStringLiteral("master"), QStringLiteral("origin/main"), QStringLiteral("origin/master")}) {
        if (branch.isEmpty() || branch == current || branch.section(u'/', 1) == current || (branch != preferred && !names.contains(branch))) {
            continue;
        }
        const GitOutput base = runGitWorker(store.git, {"merge-base", "HEAD", branch});
        if (base.ok) {
            const QString commit = QString::fromLatin1(base.data.trimmed());
            const GitOutput tree = runGitWorker(store.git, {"rev-parse", "--verify", "--quiet", commit + QStringLiteral("^{tree}")});
            return ForkPoint{QString::fromLatin1(tree.data.trimmed()), branch};
        }
    }
    return std::nullopt;
}

CheckpointQueue::CheckpointQueue(QString parentFolder, QObject* parent)
    : QObject(parent), parentFolder_(std::move(parentFolder)), timer_(new QTimer(this)) {
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, [this] {
        QElapsedTimer cost;
        cost.start();
        sinceAutomatic_.start();
        take(Checkpoint::Kind::Automatic, {}, this, [this, cost](const auto&, const QString&) { lastCostMs_ = cost.elapsed(); });
        // 每次開專案清一次就夠 / Once per opened project is enough.
        if (!std::exchange(pruned_, true)) {
            run(nullptr, [](const CheckpointStore& store, const QString&) {
                if (store.isValid()) {
                    pruneCheckpoints(store, kDefaultDays, kDefaultMaxBytes);
                    pruneOwnEdits(store, QDateTime::currentDateTime());
                }
            });
        }
    });
}

CheckpointQueue::~CheckpointQueue() {
    if (git_.cancelled) {
        git_.cancelled->store(true);
    }
}

void CheckpointQueue::setProject(const QString& folder, Scope scope) {
    if (git_.cancelled) {
        git_.cancelled->store(true);
    }
    timer_->stop();
    sinceAutomatic_.invalidate();
    pruned_ = false;
    git_ = checkpointContext(folder);
    if (scope == Scope::ProjectOnly) {
        // 指定子目錄不代表准許讀取上層倉庫的審查意見或快照。
        // Selecting a subdirectory does not grant access to reviews or snapshots of its parent repository.
        for (const char* key : {"GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_COMMON_DIR"}) {
            git_.environment.remove(QLatin1String(key));
        }
        git_.environment.insert(QStringLiteral("GIT_CEILING_DIRECTORIES"), QFileInfo(folder).absolutePath());
    }
    store_ = std::make_shared<std::optional<CheckpointStore>>();
}

void CheckpointQueue::scheduleAutomatic() {
    // 計時器在跑時不重設，否則連續修改會一直延後 / A running timer is left alone, or constant changes would postpone it for ever.
    if (!hasProject() || timer_->isActive()) {
        return;
    }
    const qint64 gap = std::max(kMinimumGapMs, lastCostMs_ * kCostShare);
    const qint64 left = sinceAutomatic_.isValid() ? gap - sinceAutomatic_.elapsed() : 0;
    timer_->start(static_cast<int>(std::max<qint64>(kSettleMs, left)));
}

void CheckpointQueue::run(QObject* context, Task task, std::function<void()> done) {
    enqueue(context, std::move(task), std::move(done), false);
}

void CheckpointQueue::keep(Task task, QObject* context, std::function<void()> done) {
    enqueue(context, std::move(task), std::move(done), true);
}

void CheckpointQueue::enqueue(QObject* context, Task task, std::function<void()> done, bool always) {
    if (!hasProject()) {
        return;
    }
    if (always && !done) {
        start(std::move(task), true);
        return;
    }
    auto* watcher = new QFutureWatcher<void>(this);
    connect(watcher, &QFutureWatcherBase::finished, this,
            [this, watcher, project = store_, guard = QPointer<QObject>(context), hasContext = context != nullptr, done = std::move(done)] {
        watcher->deleteLater();
        if (done && project == store_ && (!hasContext || guard)) {
            done();
        }
    });
    watcher->setFuture(start(std::move(task), always));
}

QFuture<void> CheckpointQueue::start(Task task, bool always) {
    return QtConcurrent::run(checkpointPool(), [git = git_, parent = parentFolder_, store = store_, task = std::move(task), always] {
        if (!always && git.cancelled->load()) {
            return;
        }
        QString error;
        if (!*store || !(*store)->isValid()) {
            *store = openCheckpointStore(git, parent, &error);
        }
        task(**store, error);
    });
}

void CheckpointQueue::take(Checkpoint::Kind kind, const QString& label, QObject* context,
                           std::function<void(std::optional<Checkpoint>, const QString&)> done) {
    struct Result {
        std::optional<Checkpoint> point;
        QString error;
    };
    auto result = std::make_shared<Result>();
    run(context, [result, kind, label](const CheckpointStore& store, const QString& error) {
        result->error = error;
        if (store.isValid()) {
            bool incomplete = false;
            const bool handoff = kind == Checkpoint::Kind::Handoff;
            const QString tree = snapshotTree(store, &result->error, handoff ? &incomplete : nullptr);
            if (incomplete && result->error.isEmpty()) {
                result->error = tr("Some new files were skipped. The handoff checkpoint was not saved.");
            }
            if (result->error.isEmpty()) {
                result->point = recordCheckpoint(store, tree, kind, label);
                if (handoff && !result->point) {
                    result->error = tr("The handoff checkpoint could not be saved.");
                }
            }
        }
    }, [this, result, done = std::move(done)] {
        if (result->point) {
            emit recorded(*result->point);
        }
        if (done) {
            done(result->point, result->error);
        }
    });
}

void CheckpointQueue::takeHandoff(QObject* context, std::function<void(std::optional<Checkpoint>, const QString&)> done) {
    take(Checkpoint::Kind::Handoff, {}, context, std::move(done));
}

}  // namespace je
