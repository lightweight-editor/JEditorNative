#include "core/Comparison.h"

#include "core/LspTypes.h"
#include "core/TextEncodings.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QSaveFile>

#include <algorithm>

namespace je {
namespace {

// Myers 的追蹤表隨編輯距離平方成長。超過約 9 MiB 時改用整段比較。
// Bound the quadratic Myers trace near 9 MiB and group larger replacements into a single block.
constexpr int kEditDistance = 1536;
constexpr int kMaxFiles = 50000;
constexpr int kChunkSize = 64 * 1024;
constexpr int kPreviewBytes = 1024 * 1024;
constexpr int kPreviewLines = 30000;

QString tr(const char* message) {
    return QCoreApplication::translate("Comparison", message);
}

QString key(const QString& path) {
    const QString absolute = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    return absolute.toCaseFolded();
#else
    return absolute;
#endif
}

bool isLink(const QFileInfo& info) {
    return info.isSymLink() || info.isJunction() || info.isShortcut();
}

// Qt 會跟隨父目錄裡的連結。每次存檔前連父目錄也要重新確認。
// Checking only the last component misses a parent swapped for a junction between scan and copy.
bool safeParents(const QString& path) {
    QDir dir = QFileInfo(path).absoluteDir();
    while (!dir.isRoot()) {
        const QFileInfo info(dir.absolutePath());
        // macOS 的 /var、/tmp 是系統連結，使用者無法替換，不算不安全的父目錄
        // macOS's /var and /tmp are system links that users cannot swap, so they do not make a parent unsafe.
        if ((isLink(info) && !isSystemLink(info.absoluteFilePath())) || (info.exists() && !info.isDir())) {
            return false;
        }
        // UNC 等路徑的頂端未必被 isRoot 認出，路徑不再變短時就停，免得無窮迴圈。
        // The top of a UNC path is not always reported by isRoot; stop once the path stops shrinking.
        const QDir parent = info.absoluteDir();
        if (parent.absolutePath() == dir.absolutePath()) {
            break;
        }
        dir = parent;
    }
    return true;
}

bool isRegular(const QFileInfo& info) {
    return !isLink(info) && info.isFile() && safeParents(info.absoluteFilePath());
}

QByteArray fingerprint(const QString& path, const std::atomic_bool& cancel, QSaveFile* destination = nullptr) {
    QFile file(path);
    if (!isRegular(QFileInfo(path)) || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray chunk(kChunkSize, Qt::Uninitialized);
    while (!cancel.load()) {
        const qint64 count = file.read(chunk.data(), chunk.size());
        if (count < 0 || (destination && count > 0 && destination->write(chunk.constData(), count) != count)) {
            return {};
        }
        if (count == 0) {
            return hash.result();
        }
        hash.addData(QByteArrayView(chunk.constData(), static_cast<qsizetype>(count)));
    }
    return {};
}

bool matches(const QString& path, const QByteArray& expected, const std::atomic_bool& cancel) {
    if (cancel.load()) {
        return false;
    }
    if (!expected.isEmpty()) {
        return fingerprint(path, cancel) == expected;
    }
    const QFileInfo file(path);
    return !file.exists() && !isLink(file) && safeParents(path);
}

bool isMetadata(const QString& name) {
    const QString lower = name.toLower();
    return lower == ".git" || lower == ".svn" || lower == ".hg";
}

struct Index {
    QMap<QString, ComparedFile> files;
    int skipped = 0;
    QString error;
};

bool indexFile(Index& index, const QString& relative, const QString& path, bool left, const std::atomic_bool& cancel) {
#ifdef Q_OS_WIN
    const auto name = relative.toCaseFolded();
#else
    const auto& name = relative;
#endif
    if (index.files.size() >= kMaxFiles && !index.files.contains(name)) {
        index.error = tr("Too many files. Compare smaller folders.");
        return false;
    }
    auto& row = index.files[name];
    if (row.relative.isEmpty()) {
        row.relative = relative;
    }
    auto& hash = left ? row.left : row.right;
    if (!hash.isEmpty() || (hash = fingerprint(path, cancel)).isEmpty()) {
        index.error = tr("Cannot safely read %1.").arg(path);
        return false;
    }
    return true;
}

void scan(Index& index, const QString& root, bool left, const std::atomic_bool& cancel) {
    QStringList pending = {root};
    const QDir base(root);
    constexpr auto entries = QDir::Files | QDir::Dirs | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
    while (!pending.isEmpty() && !cancel.load()) {
        const QString path = pending.takeLast();
        const QDir dir(path);
        if (isLink(QFileInfo(path)) || !safeParents(path) || !dir.isReadable()) {
            index.error = tr("Cannot safely read %1.").arg(path);
            return;
        }
        const auto items = dir.entryInfoList(entries, QDir::NoSort);
        for (const auto& item : items) {
            if (cancel.load()) {
                return;
            }
            const QString file = item.absoluteFilePath();
            if (isLink(item) || isMetadata(item.fileName()) || (!item.isDir() && !item.isFile())) {
                ++index.skipped;
            } else if (item.isDir()) {
                pending.append(file);
            } else if (!indexFile(index, base.relativeFilePath(file), file, left, cancel)) {
                return;
            }
        }
    }
}

bool isWithin(const QString& path, const QString& parent) {
    return path == parent || path.startsWith(parent.endsWith(u'/') ? parent : parent + u'/');
}

bool validRelative(const QString& relative) {
    if (relative.isEmpty() || QDir::isAbsolutePath(relative) || relative.contains(u'\\') || relative.contains(u':')) {
        return false;
    }
    const auto parts = relative.split(u'/');
    return std::none_of(parts.cbegin(), parts.cend(), [](const QString& part) {
        return part.isEmpty() || part == "." || part == ".." || isMetadata(part);
    });
}

bool copyFile(const FileTransfer& transfer, const std::atomic_bool& cancel) {
    const QString& path = transfer.destination;
    if (transfer.sourceHash.isEmpty() || !matches(path, transfer.destinationHash, cancel)
        || !matches(transfer.source, transfer.sourceHash, cancel)) {
        return false;
    }
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !safeParents(path)) {
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (fingerprint(transfer.source, cancel, &file) != transfer.sourceHash
        || !matches(path, transfer.destinationHash, cancel) || cancel.load()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

}  // namespace

TextComparison compareText(const QString& left, const QString& right) {
    TextComparison result;
    result.left = left.split(u'\n');
    result.right = right.split(u'\n');
    result.hunks = diffHunks(result.left, result.right, kEditDistance);
    if (!result.hunks.isEmpty() || left == right) {
        return result;
    }
    const int rows = static_cast<int>(std::min(result.left.size(), result.right.size()));
    int prefix = 0;
    while (prefix < rows && result.left.at(prefix) == result.right.at(prefix)) {
        ++prefix;
    }
    int suffix = 0;
    while (suffix < rows - prefix && result.left.at(result.left.size() - 1 - suffix) == result.right.at(result.right.size() - 1 - suffix)) {
        ++suffix;
    }
    result.coarse = true;
    result.hunks.append({prefix, static_cast<int>(result.left.size()) - prefix - suffix,
                         prefix, static_cast<int>(result.right.size()) - prefix - suffix});
    return result;
}

FolderComparison compareFolders(const QString& left, const QString& right, const std::atomic_bool& cancel) {
    FolderComparison result;
    result.left = QFileInfo(left).absoluteFilePath();
    result.right = QFileInfo(right).absoluteFilePath();
    if (left.isEmpty() || right.isEmpty() || !QFileInfo(left).isDir() || !QFileInfo(right).isDir()
        || isWithin(key(left), key(right)) || isWithin(key(right), key(left))) {
        result.error = tr("Choose two separate folders. Neither can contain the other.");
        return result;
    }
    Index index;
    scan(index, result.left, true, cancel);
    if (index.error.isEmpty() && !cancel.load()) {
        scan(index, result.right, false, cancel);
    }
    result.skipped = index.skipped;
    result.error = index.error;
    if (result.error.isEmpty()) {
        for (const auto& file : std::as_const(index.files)) {
            if (cancel.load()) {
                break;
            }
            if (!validRelative(file.relative)
                || (file.left.isEmpty() && !matches(QDir(left).filePath(file.relative), {}, cancel))
                || (file.right.isEmpty() && !matches(QDir(right).filePath(file.relative), {}, cancel))) {
                ++result.skipped;
            } else if (file.left == file.right) {
                ++result.identical;
            } else {
                result.differences.append(file);
            }
        }
    }
    if (cancel.load()) {
        result.error = tr("Comparison canceled.");
        result.differences.clear();
    }
    return result;
}

QList<FileTransfer> planTransfers(const FolderComparison& folders, const QList<int>& selected, CopyDirection direction) {
    QList<FileTransfer> result;
    if (!folders.error.isEmpty()) {
        return result;
    }
    for (int row : selected) {
        if (row < 0 || row >= folders.differences.size()) {
            continue;
        }
        const auto& file = folders.differences.at(row);
        if (!validRelative(file.relative)) {
            continue;
        }
        const QString left = QDir(folders.left).filePath(file.relative);
        const QString right = QDir(folders.right).filePath(file.relative);
        if (direction == CopyDirection::ToRight && !file.left.isEmpty()) {
            result.append({left, right, file.left, file.right});
        } else if (direction == CopyDirection::ToLeft && !file.right.isEmpty()) {
            result.append({right, left, file.right, file.left});
        }
    }
    return result;
}

TransferResult copyComparedFiles(const QList<FileTransfer>& transfers, const QStringList& protectedPaths,
                                 const std::atomic_bool& cancel) {
    TransferResult result;
    QSet<QString> blocked;
    for (const auto& path : protectedPaths) {
        blocked.insert(key(path));
        const auto canonical = QFileInfo(path).canonicalFilePath();
        if (!canonical.isEmpty()) {
            blocked.insert(key(canonical));
        }
    }
    for (const auto& item : transfers) {
        if (blocked.contains(key(item.destination)) || blocked.contains(key(item.source))) {
            const auto path = blocked.contains(key(item.source)) ? item.source : item.destination;
            result.error = tr("Save or close the affected editors first. %1").arg(path);
            return result;
        }
    }
    for (const auto& item : transfers) {
        if (!copyFile(item, cancel)) {
            result.error = cancel.load() ? tr("Synchronization canceled.")
                                         : tr("Copy stopped. Refresh and check for changed or inaccessible files. %1").arg(item.destination);
            break;
        }
        ++result.copied;
    }
    return result;
}

TextSnapshot readComparisonFile(const QString& path, bool editable) {
    TextSnapshot result;
    result.path = path;
    QFile file(path);
    if (!isRegular(QFileInfo(path)) || !file.open(QIODevice::ReadOnly)) {
        result.error = tr("Cannot safely read %1.").arg(path);
        return result;
    }
    const auto bytes = file.read(kPreviewBytes + 1);
    result.encoding = detectEncoding(bytes);
    const auto text = decodeText(bytes, result.encoding);
    if (bytes.size() > kPreviewBytes || file.error() != QFile::NoError || !text || text->contains(QChar::Null)
        || text->contains(QChar::ParagraphSeparator) || text->count(u'\n') > kPreviewLines
        || text->count(u'\r') > kPreviewLines || encodeText(*text, result.encoding) != bytes) {
        result.error = tr("This file is too large or cannot be compared as text. %1").arg(path);
        return result;
    }
    result.separator = text->contains("\r\n") ? QStringLiteral("\r\n") : text->contains(u'\r') ? QStringLiteral("\r") : QStringLiteral("\n");
    result.text = *text;
    result.text.replace("\r\n", "\n").replace(u'\r', u'\n');
    if (editable && QString(result.text).replace(u'\n', result.separator) != *text) {
        result.error = tr("Normalize the mixed line endings in %1 before editing.").arg(path);
    }
    result.digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    return result;
}

}  // namespace je
