#include "core/FileIndex.h"

#include "core/BackgroundTasks.h"

#include <QDir>
#include <QDirIterator>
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

namespace {

constexpr qsizetype kProgressInterval = 64;

QStringList scanFiles(const QString& root, int limit, const std::atomic_bool* cancel, const QStringList& excluded,
                      QPromise<QStringList>* progress) {
    QStringList result;
    const QDir rootDir(root);
    if (root.isEmpty() || !rootDir.exists()) {
        return result;
    }
    QSet<QString> excludedKeys;
    for (const QString& folder : excluded) {
        excludedKeys.insert(QDir::cleanPath(folder).toLower());
    }
    // 逐項讀取單層目錄，避免巨大目錄的暫存清單，並整棵略過已排除的子目錄。
    // Stream one level at a time to avoid materializing large directories and skip entire excluded subtrees.
    QStringList pending = {rootDir.absolutePath()};
    while (!pending.isEmpty() && result.size() < limit) {
        if (cancel != nullptr && cancel->load()) {
            return {};
        }
        QDirIterator entries(pending.takeLast(), QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
        while (entries.hasNext()) {
            if (cancel && cancel->load()) {
                return {};
            }
            const QFileInfo entry = entries.nextFileInfo();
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
            if (progress && result.size() % kProgressInterval == 0) {
                progress->setProgressValue(static_cast<int>(result.size()));
            }
            if (result.size() >= limit) {
                break;
            }
        }
    }
    if (cancel && cancel->load()) {
        return {};
    }
    if (progress) {
        progress->setProgressValue(static_cast<int>(result.size()));
    }
    result.sort(Qt::CaseInsensitive);
    return result;
}

}  // namespace

QStringList scanProjectFiles(const QString& root, int limit, const std::atomic_bool* cancel, const QStringList& excluded) {
    return scanFiles(root, limit, cancel, excluded, nullptr);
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
    const bool changedProject = root_ != root || excluded_ != excluded;
    root_ = root;
    excluded_ = excluded;
    ready_ = false;
    files_.clear();
    ++generation_;
    emit rebuilding();
    if (changedProject) {
        emit projectChanged();
    }
    if (root.isEmpty()) {
        return;
    }
    cancel_ = std::make_shared<std::atomic_bool>(false);
    watcher_ = new QFutureWatcher<QStringList>(this);
    BackgroundTasks::instance().watch(watcher_, tr("Indexing project files…"), [this, job = watcher_] {
        if (watcher_ == job) {
            cancelRunning();
            emit cancelled();
        }
    }, BackgroundTasks::Progress::Count);
    connect(watcher_, &QFutureWatcher<QStringList>::finished, this, [this] {
        files_ = watcher_->result();
        ready_ = true;
        watcher_->deleteLater();
        watcher_ = nullptr;
        emit ready();
    });
    const std::shared_ptr<std::atomic_bool> cancel = cancel_;
    watcher_->setFuture(QtConcurrent::run([root, cancel, excluded](QPromise<QStringList>& promise) {
        promise.setProgressRange(0, kFileLimit);
        promise.addResult(scanFiles(root, kFileLimit, cancel.get(), excluded, &promise));
    }));
}

}  // namespace je
