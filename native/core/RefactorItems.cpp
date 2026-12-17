#include "core/RefactorItems.h"

#include "core/RefactorPlan.h"

#include <QCryptographicHash>
#include <QDirIterator>
#include <QFile>
#include <QSaveFile>
#include <QTemporaryDir>

namespace je {

namespace {

constexpr qsizetype kChunk = 64 * 1024;
constexpr qint64 kMaxBytes = 1024LL * 1024 * 1024;
constexpr int kMaxEntries = 4096;

QByteArray streamFile(const QString& source, const QString& target, qint64& remaining, const std::atomic_bool& cancel) {
    QFile file(source);
    QSaveFile out(target);
    if (!file.open(QIODevice::ReadOnly) || file.size() > remaining || (!target.isEmpty() && !out.open(QIODevice::WriteOnly))) {
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        const auto data = file.read(kChunk);
        if (cancel.load() || data.isEmpty() || data.size() > remaining || (out.isOpen() && out.write(data) != data.size())) {
            return {};
        }
        remaining -= data.size();
        hash.addData(data);
    }
    if (file.error() != QFile::NoError || cancel.load()) {
        return {};
    }
    if (out.isOpen()) {
        out.setPermissions(file.permissions());
        if (!out.commit()) {
            return {};
        }
    }
    return hash.result();
}

bool inspectEntry(RefactorItem& item, const QFileInfo& info, const QString& target, qint64& remaining,
                  const std::atomic_bool& cancel) {
    if (cancel.load() || item.entries.size() >= kMaxEntries || info.isSymLink() || info.isJunction()) {
        return false;
    }
    const auto relative = QDir(item.path).relativeFilePath(info.filePath());
    if (info.isDir()) {
        item.entries.insert(relative, {});
        return target.isEmpty() || QDir().mkdir(target);
    }
    if (!info.isFile()) {
        return false;
    }
    const QByteArray version = streamFile(info.filePath(), target, remaining, cancel);
    if (version.isEmpty()) {
        return false;
    }
    item.entries.insert(relative, version);
    return true;
}

std::optional<RefactorItem> scan(const QString& root, const QString& source, const QString& target,
                                 const std::atomic_bool& cancel) {
    if (!refactorPathAllowed(root, source)) {
        return {};
    }
    const QFileInfo info(source);
    qint64 remaining = kMaxBytes;
    RefactorItem item{root, source, {}, info.isDir()};
    if (!inspectEntry(item, info, target, remaining, cancel)) {
        return {};
    }
    if (item.directory) {
        QDirIterator it(source, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const auto entry = it.nextFileInfo();
            const QString relative = QDir(source).relativeFilePath(entry.filePath());
            const QString output = target.isEmpty() ? QString() : QDir(target).filePath(relative);
            if (!inspectEntry(item, entry, output, remaining, cancel)) {
                return {};
            }
        }
    }
    return item;
}

}  // namespace

std::optional<RefactorItem> inspectRefactorItem(const QString& root, const QString& path, const std::atomic_bool& cancel) {
    return scan(root, path, {}, cancel);
}

bool trashRefactorItem(const RefactorItem& item, const std::atomic_bool& cancel) {
    return inspectRefactorItem(item.root, item.path, cancel) == item && !cancel.load() && QFile::moveToTrash(item.path);
}

bool copyRefactorItem(const QString& root, const QString& path, const QString& target, const std::atomic_bool& cancel) {
    if (cancel.load() || !refactorPathAllowed(root, path) || !refactorPathAllowed(root, target) || QFileInfo::exists(target)
        || pathKey(target).startsWith(pathKey(path) + u'/')) {
        return false;
    }
    // 在同一檔案系統暫存整棵樹，只在完整複製並重新核對來源後才公布新名稱。
    // Stage on the same filesystem. Publish one new entry only after copying and rechecking the source.
    QString parent = QFileInfo(target).absolutePath();
    while (!QFileInfo::exists(parent)) {
        const QString next = QFileInfo(parent).absolutePath();
        if (next == parent) {
            return false;
        }
        parent = next;
    }
    QTemporaryDir staging(QDir(parent).filePath(QStringLiteral(".jeditor-copy-XXXXXX")));
    const auto relative = QDir(parent).relativeFilePath(target);
    const auto first = relative.section(u'/', 0, 0);
    const auto staged = staging.filePath(relative);
    if (!staging.isValid() || !QDir().mkpath(QFileInfo(staged).absolutePath())) {
        return false;
    }
    const auto source = scan(root, path, staged, cancel);
    const auto entry = QDir(parent).filePath(first);
    return source && inspectRefactorItem(root, path, cancel) == source && refactorPathAllowed(root, entry)
           && !QFileInfo::exists(entry) && !cancel.load() && QDir().rename(staging.filePath(first), entry);
}

}  // namespace je
