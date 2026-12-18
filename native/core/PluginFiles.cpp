#include "core/PluginFiles.h"

#include "core/PluginMarketplace.h"
#include "core/PluginRegistry.h"

#include <QApplicationStatic>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QThreadPool>

#include <algorithm>

namespace je {

namespace {

constexpr int kMaxIdLength = 160;
constexpr int kMaxEntries = 20000;
constexpr qint64 kMaxTreeBytes = 256LL * 1024 * 1024;
constexpr qint64 kChunk = 64 * 1024;

bool failed(QString* error, const QString& message) {
    if (error) {
        *error = message;
    }
    return false;
}

bool safeComponent(const QString& part) {
    static const QRegularExpression reserved(
        QStringLiteral(R"(^(?:con|prn|aux|nul|com[0-9]|lpt[0-9])(?:\.|$)|[\\/:*?"<>|\x00-\x1f])"),
        QRegularExpression::CaseInsensitiveOption);
    return !part.isEmpty() && !part.endsWith(u'.') && !part.endsWith(u' ') && !reserved.match(part).hasMatch();
}

bool containsPath(const QString& root, const QString& child) {
    const QString relative = QDir(root).relativeFilePath(child);
    return QDir::isRelativePath(relative) && relative != QStringLiteral("..") && !relative.startsWith(QStringLiteral("../"));
}

QByteArray manifestBytes(const QString& directory, QString* error) {
    return readPluginFile(QDir(directory).filePath(QStringLiteral("plugin.json")), kMaxPluginManifestBytes, error);
}

QByteArray digest(const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

std::optional<QByteArray> installedDigest(const QString& target, const QString& id, QString* error) {
    const QFileInfo info(target);
    if (pluginLink(info)) {
        failed(error, QStringLiteral("linked plugin directory: %1").arg(target));
        return std::nullopt;
    }
    if (!info.exists()) {
        return QByteArray();
    }
    const auto bytes = manifestBytes(target, error);
    const auto plugin = parsePluginManifest(bytes, target, false, error);
    if (!plugin || plugin->id != id) {
        failed(error, QStringLiteral("not the installed plugin '%1': %2").arg(id, target));
        return std::nullopt;
    }
    return digest(bytes);
}

bool copyFile(const QFileInfo& info, const QString& target, qint64& available, const std::atomic_bool& cancel, QString* error) {
    QFile source(info.filePath());
    QSaveFile destination(target);
    if (!source.open(QIODevice::ReadOnly) || !destination.open(QIODevice::WriteOnly)) {
        return failed(error, QStringLiteral("cannot copy %1").arg(info.fileName()));
    }
    while (!source.atEnd() && !cancel.load()) {
        const auto bytes = source.read(kChunk);
        if (bytes.isEmpty() || bytes.size() > available || destination.write(bytes) != bytes.size()) {
            return failed(error, QStringLiteral("cannot copy %1 or plugin size limit reached").arg(info.fileName()));
        }
        available -= bytes.size();
    }
    if (cancel.load() || source.error() != QFile::NoError || source.pos() != info.size()) {
        return failed(error, QStringLiteral("copy interrupted: %1").arg(info.fileName()));
    }
    if (info.isExecutable()) {
        destination.setPermissions(destination.permissions() | QFileDevice::ExeOwner);
    }
    return destination.commit() || failed(error, destination.errorString());
}

bool walkTree(const QString& source, const QString& target, const std::atomic_bool& cancel, QString* error) {
    const QDir root(source);
    QStringList folders{source};
    qint64 available = kMaxTreeBytes;
    int count = 0;
    while (!folders.isEmpty() && !cancel.load()) {
        const QFileInfo folder(folders.takeLast());
        if (pluginLink(folder) || !folder.isDir() || !folder.isReadable()) {
            return failed(error, QStringLiteral("invalid plugin folder: %1").arg(folder.filePath()));
        }
        QDirIterator it(folder.filePath(), QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        while (it.hasNext() && !cancel.load()) {
            const auto info = it.nextFileInfo();
            if (pluginLink(info) || ++count > kMaxEntries || !safeComponent(info.fileName())) {
                return failed(error, QStringLiteral("unsafe plugin entry or entry limit reached: %1").arg(info.fileName()));
            }
            if (!target.isEmpty() && info.fileName().compare(QStringLiteral(".git"), Qt::CaseInsensitive) == 0) {
                continue;
            }
            const auto relative = root.relativeFilePath(info.filePath());
            if (!validPluginPath(relative)) {
                return failed(error, QStringLiteral("invalid plugin path: %1").arg(relative));
            }
            const auto destination = QDir(target).filePath(relative);
            if (info.isDir()) {
                if (!target.isEmpty() && !QDir().mkpath(destination)) {
                    return failed(error, QStringLiteral("cannot create %1").arg(relative));
                }
                folders.append(info.filePath());
            } else if (!info.isFile()) {
                return failed(error, QStringLiteral("unsupported plugin file: %1").arg(relative));
            } else if (!target.isEmpty() && !copyFile(info, destination, available, cancel, error)) {
                return false;
            }
        }
    }
    return !cancel.load() || failed(error, QStringLiteral("cancelled"));
}

}  // namespace

namespace {

// 隨 QApplication 一起銷毀，不是在行程結束時：那時工作執行緒已被系統終止，解構會永遠等下去。
// Destroyed with QApplication rather than at process exit, when Windows has already ended the worker
// threads and the destructor would wait for them forever.
struct PluginPool final : QThreadPool {
    PluginPool() { setMaxThreadCount(1); }
};

Q_APPLICATION_STATIC(PluginPool, pluginFilePoolInstance)

}  // namespace

QThreadPool* pluginFilePool() {
    return pluginFilePoolInstance();
}

bool validPluginId(const QString& id) {
    static const QRegularExpression allowed(QStringLiteral(R"(\A[\p{L}\p{N}_][\p{L}\p{N}_.+-]*\z)"));
    return id.size() <= kMaxIdLength && safeComponent(id) && allowed.match(id).hasMatch();
}

bool validPluginPath(const QString& relative) {
    if (relative.isEmpty() || QDir::isAbsolutePath(relative)) {
        return false;
    }
    const auto parts = relative.split(u'/');
    return std::all_of(parts.cbegin(), parts.cend(), safeComponent);
}

bool pluginLink(const QFileInfo& info) {
    return info.isSymLink() || info.isJunction() || info.isShortcut();
}

QString pluginChild(const QString& root, const QString& relative) {
    if (!validPluginPath(relative) || root.isEmpty() || pluginLink(QFileInfo(root))) {
        return {};
    }
    auto path = root;
    for (const auto& part : relative.split(u'/')) {
        path = QDir(path).filePath(part);
        if (pluginLink(QFileInfo(path))) {
            return {};
        }
    }
    return path;
}

QByteArray readPluginFile(const QString& path, qint64 limit, QString* error) {
    const QFileInfo info(path);
    QFile file(path);
    if (!info.isFile() || pluginLink(info) || info.size() > limit || !file.open(QIODevice::ReadOnly)) {
        failed(error, QStringLiteral("cannot read %1 (missing, linked or too large)").arg(path));
        return {};
    }
    auto bytes = file.read(limit + 1);
    if (bytes.size() != info.size() || file.error() != QFile::NoError) {
        failed(error, QStringLiteral("incomplete read: %1").arg(path));
        return {};
    }
    return bytes;
}

std::optional<PluginInstallPlan> planPluginInstall(const QString& source, const QString& pluginsDir,
                                                  const QString& expectedId, QString* error) {
    const QFileInfo folder(source);
    if (source.isEmpty() || pluginsDir.isEmpty() || !folder.isDir() || pluginLink(folder)
        || pluginLink(QFileInfo(pluginsDir)) || containsPath(folder.absoluteFilePath(), QFileInfo(pluginsDir).absoluteFilePath())) {
        failed(error, QStringLiteral("invalid or overlapping plugin folders"));
        return std::nullopt;
    }
    const auto bytes = manifestBytes(source, error);
    if (bytes.isEmpty()) {
        return std::nullopt;
    }
    const auto info = parsePluginManifest(bytes, source, false, error);
    if (!info) {
        return std::nullopt;
    }
    if (!expectedId.isEmpty() && info->id != expectedId) {
        failed(error, QStringLiteral("plugin.json says '%1', the index says '%2'").arg(info->id, expectedId));
        return std::nullopt;
    }
    const auto target = QDir(pluginsDir).absoluteFilePath(info->id);
    if (containsPath(target, folder.absoluteFilePath())) {
        failed(error, QStringLiteral("the source is inside the installed plugin"));
        return std::nullopt;
    }
    const auto previous = installedDigest(target, info->id, error);
    if (!previous) {
        return std::nullopt;
    }
    return PluginInstallPlan{source, pluginsDir, info->id, info->name, digest(bytes), *previous};
}

bool checkPluginTree(const QString& path, const std::atomic_bool& cancel, QString* error) {
    return walkTree(path, {}, cancel, error);
}

bool copyPluginTree(const QString& source, const QString& target, const std::atomic_bool& cancel, QString* error) {
    if (source.isEmpty() || target.isEmpty() || pluginLink(QFileInfo(target)) || !QDir().mkpath(target)) {
        return failed(error, QStringLiteral("cannot create plugin staging area"));
    }
    return walkTree(source, target, cancel, error);
}

bool replacePluginTree(QTemporaryDir& transaction, const QString& target, QString* error) {
    const auto oldPath = transaction.filePath(QStringLiteral("previous"));
    const auto staged = transaction.filePath(QStringLiteral("new"));
    const bool exists = QFileInfo::exists(target);
    QDir dir;
    if (!transaction.isValid() || pluginLink(QFileInfo(target)) || (exists && !dir.rename(target, oldPath))) {
        return failed(error, QStringLiteral("cannot move %1").arg(target));
    }
    if (dir.rename(staged, target)) {
        return true;
    }
    if (exists && !dir.rename(oldPath, target)) {
        transaction.setAutoRemove(false);
        return failed(error, QStringLiteral("restore the previous plugin from %1").arg(oldPath));
    }
    return failed(error, QStringLiteral("cannot install %1").arg(target));
}

bool installPlugin(const PluginInstallPlan& plan, const std::atomic_bool& cancel, QString* error) {
    if (!validPluginId(plan.id) || cancel.load()) {
        return failed(error, QStringLiteral("cancelled or invalid plugin identifier"));
    }
    const auto current = planPluginInstall(plan.source, plan.pluginsDir, plan.id, error);
    if (cancel.load() || !current || current->sourceDigest != plan.sourceDigest
        || current->installedDigest != plan.installedDigest || !QDir().mkpath(plan.pluginsDir)) {
        return failed(error, QStringLiteral("cancelled or plugin changed before installation"));
    }
    QTemporaryDir transaction(QDir(plan.pluginsDir).filePath(QStringLiteral(".install-XXXXXX")));
    const auto target = QDir(plan.pluginsDir).filePath(plan.id);
    const auto staged = transaction.filePath(QStringLiteral("new"));
    if (!transaction.isValid() || !copyPluginTree(plan.source, staged, cancel, error)
        || (!plan.installedDigest.isEmpty() && !checkPluginTree(target, cancel, error))) {
        return false;
    }
    const auto previous = installedDigest(target, plan.id, error);
    if (!previous || *previous != plan.installedDigest || digest(manifestBytes(staged, error)) != plan.sourceDigest) {
        return failed(error, QStringLiteral("the plugin changed during installation"));
    }
    return !cancel.load() && replacePluginTree(transaction, target, error);
}

bool removePlugin(const QString& pluginsDir, const QString& id, const std::atomic_bool& cancel, QString* error) {
    if (!validPluginId(id) || pluginsDir.isEmpty() || pluginLink(QFileInfo(pluginsDir))) {
        return failed(error, QStringLiteral("invalid plugin id or directory"));
    }
    const auto target = QDir(pluginsDir).filePath(id);
    const auto previous = installedDigest(target, id, error);
    if (!previous || cancel.load()) {
        return false;
    }
    if (previous->isEmpty()) {
        return true;
    }
    if (!checkPluginTree(target, cancel, error) || installedDigest(target, id, error) != previous) {
        return false;
    }
    QTemporaryDir transaction(QDir(pluginsDir).filePath(QStringLiteral(".remove-XXXXXX")));
    if (cancel.load() || !transaction.isValid() || !QDir().rename(target, transaction.filePath(QStringLiteral("previous")))) {
        return failed(error, QStringLiteral("cannot remove %1").arg(target));
    }
    return true;
}

bool installPluginFolder(const QString& source, const QString& pluginsDir, const QString& expectedId, QString* error) {
    if (!validPluginId(expectedId)) {
        return failed(error, QStringLiteral("invalid plugin identifier"));
    }
    const auto plan = planPluginInstall(source, pluginsDir, expectedId, error);
    return plan && installPlugin(*plan, false, error);
}

bool removeInstalledPlugin(const QString& pluginsDir, const QString& id, QString* error) {
    return removePlugin(pluginsDir, id, false, error);
}

}  // namespace je
