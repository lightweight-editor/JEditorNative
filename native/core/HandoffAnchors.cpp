#include "core/HandoffAnchors.h"

#include "core/Review.h"

#include <QDir>
#include <QFileInfo>
#include <algorithm>

namespace je {

namespace {

constexpr int kMaxCandidates = 200;
constexpr int kMaxFile = 512 * 1024;
constexpr int kMaxScan = 16 * 1024 * 1024;
constexpr int kMaxFiles = 2048;

struct TreeFile {
    QString path;
    QByteArray blob;
    int size;
};

QList<TreeFile> treeFiles(const CheckpointStore& store, const QString& tree) {
    const auto listing = runGitWorker(store.git, {"ls-tree", "-rlz", "--full-tree", tree});
    QList<TreeFile> files;
    if (!listing.ok) return files;
    for (const auto& raw : listing.data.split('\0')) {
        const auto tab = raw.indexOf('\t');
        if (tab < 0) continue;
        const auto fields = raw.left(tab).simplified().split(' ');
        if (fields.size() != 4 || !fields[0].startsWith("100") || fields[1] != "blob") continue;
        bool ok = false;
        const int size = fields[3].toInt(&ok);
        const auto path = raw.mid(tab + 1);
        if (ok && size >= 0 && size <= kMaxFile && path.isValidUtf8()) {
            files.append({QString::fromUtf8(path), fields[2], size});
        }
    }
    return files;
}

QStringList localFiles(const QList<TreeFile>& files, const QString& preferred, bool scan, bool& truncated) {
    QStringList result;
    qsizetype left = kMaxScan;
    for (const auto& file : files) {
        if (file.path == preferred) {
            result.prepend(file.path);
        } else if (scan) {
            if (file.size > left || result.size() >= kMaxFiles) {
                truncated = true;
                continue;
            }
            left -= file.size;
            result.append(file.path);
        }
    }
    return result;
}

QMap<QString, QString> readFiles(const CheckpointStore& store, const QString& tree, const QString& path, bool scan, bool& truncated) {
    const auto files = treeFiles(store, tree);
    const QStringList desired = localFiles(files, path, scan, truncated);
    const QSet<QString> wanted(desired.cbegin(), desired.cend());
    QHash<QString, QByteArray> blobs;
    for (const auto& file : files) {
        if (wanted.contains(file.path)) blobs.insert(file.path, file.blob);
    }
    const auto contents = readBlobs(store, blobs.values(), kMaxFile);
    QMap<QString, QString> texts;
    for (auto it = blobs.constBegin(); it != blobs.constEnd(); ++it) {
        const auto bytes = contents.value(it.value());
        if (!bytes.isNull() && !bytes.contains('\0') && bytes.isValidUtf8()) {
            texts.insert(it.key(), reviewText(bytes));
        }
    }
    return texts;
}

QString sourceText(const CheckpointStore& destination, const QString& root, const PackageItem& item) {
    if (root.isEmpty() || item.tree.isEmpty() || item.deleted) return {};
    auto git = checkpointContext(root);
    git.cancelled = destination.git.cancelled;
    QString error;
    const auto source = openCheckpointStore(git, QFileInfo(destination.folder).absolutePath(), &error);
    if (!source.isValid()) return {};
    QString tree;
    for (const auto& point : checkpoints(source)) {
        if (point.tree == item.tree) {
            tree = point.tree;
            break;
        }
    }
    if (tree.isEmpty()) {
        bool incomplete = false;
        tree = snapshotTree(source, &error, &incomplete);
        if (incomplete || tree != item.tree || !error.isEmpty()) return {};
    }
    bool truncated = false;
    return readFiles(source, tree, item.path, false, truncated).value(item.path);
}

}  // namespace

QList<AnchorCandidate> resolveAnchor(const PackageItem& item, const QString& verifiedTree, const QString& source,
                                    const QMap<QString, QString>& local) {
    if (item.deleted || item.tree.isEmpty() || item.tree != verifiedTree || item.line < 1 || item.lines < 1) return {};
    const auto lines = source.split(u'\n');
    if (item.line > lines.size() || item.lines > lines.size() - item.line + 1) return {};
    const QString block = lines.mid(item.line - 1, item.lines).join(u'\n');
    if (block.trimmed().isEmpty()) return {};
    const QString needle = u'\n' + block + u'\n';
    QList<AnchorCandidate> result;
    for (auto it = local.cbegin(); it != local.cend(); ++it) {
        const QString text = u'\n' + it.value() + u'\n';
        qsizetype previous = 0;
        int line = 1;
        for (auto at = text.indexOf(needle); at >= 0; at = text.indexOf(needle, at + 1)) {
            line += static_cast<int>(QStringView(text).mid(previous, at - previous).count(u'\n'));
            previous = at;
            result.append({it.key(), line, item.lines});
            if (result.size() >= kMaxCandidates) return result;
        }
    }
    return result;
}

AnchorSearch searchAnchors(const PackageItem& item, const CheckpointStore& destination, const QString& sourceRoot,
                           const QString& localPath) {
    if (!destination.isValid()) return {};
    const QString source = sourceText(destination, sourceRoot, item);
    AnchorSearch result;
    QString error;
    bool incomplete = false;
    result.tree = snapshotTree(destination, &error, &incomplete);
    if (incomplete || !error.isEmpty() || result.tree.isEmpty()) return {};
    result.matchedSource = !source.isEmpty();
    const QString path = localPath.isEmpty() ? item.path : localPath;
    result.files = readFiles(destination, result.tree, path, result.matchedSource, result.truncated);
    if (result.matchedSource) {
        result.candidates = resolveAnchor(item, item.tree, source, result.files);
        result.truncated |= result.candidates.size() == kMaxCandidates;
    }
    for (auto it = result.files.begin(); it != result.files.end();) {
        const auto found = std::any_of(result.candidates.cbegin(), result.candidates.cend(),
                                       [&](const AnchorCandidate& value) { return value.path == it.key(); });
        if (it.key() == path || found) {
            ++it;
        } else {
            it = result.files.erase(it);
        }
    }
    return result;
}

}  // namespace je
