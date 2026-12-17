#include "core/FileIndex.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QtConcurrent/QtConcurrentRun>

namespace je {

bool isIgnoredDirectory(const QString& name) {
    static const QSet<QString> ignored = {
        ".git", ".hg", ".svn", ".venv", "venv", "env", "node_modules", "__pycache__",
        ".mypy_cache", ".pytest_cache", ".ruff_cache", ".tox", ".nox", ".idea", ".vs",
        ".vscode", "build", "dist", ".eggs", ".cache",
    };
    return ignored.contains(name) || name.endsWith(".egg-info");
}

QStringList scanProjectFiles(const QString& root, int limit, const std::atomic_bool* cancel, const QStringList& excluded) {
    QStringList result;
    const QDir rootDir(root);
    if (root.isEmpty() || !rootDir.exists()) {
        return result;
    }
    QSet<QString> excludedKeys;
    for (const QString& folder : excluded) {
        excludedKeys.insert(QDir::cleanPath(folder).toLower());
    }
    // 自己走目錄而不用 QDirIterator，才能整棵略過被忽略的資料夾
    // Walk by hand instead of QDirIterator so an ignored folder is skipped as a whole.
    QStringList pending = {rootDir.absolutePath()};
    while (!pending.isEmpty() && result.size() < limit) {
        if (cancel != nullptr && cancel->load()) {
            return {};
        }
        const QDir dir(pending.takeLast());
        const QFileInfoList entries =
            dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name);
        for (const QFileInfo& entry : entries) {
            if (cancel && cancel->load()) {
                return {};
            }
            if (entry.isSymLink() || entry.isJunction()) {
                continue;
            }
            if (entry.isDir()) {
                if (!isIgnoredDirectory(entry.fileName())
                    && !excludedKeys.contains(rootDir.relativeFilePath(entry.absoluteFilePath()).toLower())) {
                    pending.append(entry.absoluteFilePath());
                }
                continue;
            }
            result.append(rootDir.relativeFilePath(entry.absoluteFilePath()));
            if (result.size() >= limit) {
                break;
            }
        }
    }
    result.sort(Qt::CaseInsensitive);
    return result;
}

FileIndex::FileIndex(QObject* parent) : QObject(parent) {}

FileIndex::~FileIndex() {
    cancelRunning();
}

void FileIndex::cancelRunning() {
    if (cancel_) {
        cancel_->store(true);
    }
    if (watcher_ != nullptr) {
        watcher_->disconnect(this);
        watcher_->cancel();
        watcher_->deleteLater();
        watcher_ = nullptr;
    }
}

void FileIndex::rebuild(const QString& root, const QStringList& excluded) {
    cancelRunning();
    const bool changedProject = root_ != root;
    root_ = root;
    excluded_ = excluded;
    ready_ = false;
    files_.clear();
    if (changedProject) {
        emit projectChanged();
    }
    cancel_ = std::make_shared<std::atomic_bool>(false);
    watcher_ = new QFutureWatcher<QStringList>(this);
    connect(watcher_, &QFutureWatcher<QStringList>::finished, this, [this] {
        files_ = watcher_->result();
        ready_ = true;
        watcher_->deleteLater();
        watcher_ = nullptr;
        emit ready();
    });
    const std::shared_ptr<std::atomic_bool> cancel = cancel_;
    watcher_->setFuture(QtConcurrent::run(
        [root, cancel, excluded] { return scanProjectFiles(root, kFileLimit, cancel.get(), excluded); }));
}

}  // namespace je
