#include "core/FileIndex.h"

#include "core/BackgroundTasks.h"
#include "core/LspTypes.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSet>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

#include <utility>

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

bool isCancelled(const std::atomic_bool* cancel) {
    return cancel && cancel->load();
}

void appendFile(ProjectFiles& files, const QString& path, FolderRole role) {
    files.all.append(path);
    if (role == FolderRole::Sources) {
        files.sources.append(path);
    } else if (role == FolderRole::Tests) {
        files.tests.append(path);
    }
}

QList<ProjectFolder> scanRoots(const ProjectLayout& layout, QSet<QString>& boundaries, const std::atomic_bool* cancel) {
    QList<ProjectFolder> result;
    // 子根目錄各自掃一次，父目錄在交界處停下。排除的上層不能被更深的標記繞過。
    // Stop each parent at the next mark. Nested roots scan once and cannot bypass an enclosing exclusion.
    for (const auto& folder : layout.folders()) {
        if (isCancelled(cancel)) {
            return {};
        }
        boundaries.insert(folder.path.toLower());
        if (folder.role != FolderRole::Excluded && layout.contains(folder.path)) {
            const QFileInfo entry(folder.path);
            // 用 pathKey 比較，macOS 暫存資料夾 /var → /private/var 這類系統連結才不會被當成使用者連結
            // Compare keys so a macOS system link such as /var → /private/var is not taken for a user's link.
            if (entry.isDir() && !entry.isSymLink() && !entry.isJunction()
                && pathKey(entry.canonicalFilePath()).compare(pathKey(folder.path), Qt::CaseInsensitive) == 0) {
                result.append(folder);
            }
        }
    }
    result.append({layout.root(), FolderRole::Content});
    return result;
}

ProjectFiles scanFiles(const ProjectLayout& layout, int limit, const std::atomic_bool* cancel, QPromise<ProjectFiles>* progress) {
    ProjectFiles result;
    if (layout.root().isEmpty() || isCancelled(cancel)) {
        return result;
    }
    const QDir rootDir(layout.root());
    const QString source = rootDir.filePath(QStringLiteral("src"));
    QSet<QString> boundaries;
    auto pending = scanRoots(layout, boundaries, cancel);
    while (!pending.isEmpty() && result.all.size() < limit) {
        if (isCancelled(cancel)) {
            return {};
        }
        const auto folder = pending.takeLast();
        QDirIterator entries(folder.path, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
        while (result.all.size() < limit && entries.hasNext()) {
            if (isCancelled(cancel)) {
                return {};
            }
            const QFileInfo entry = entries.nextFileInfo();
            if (entry.isSymLink() || entry.isJunction()) {
                continue;
            }
            const auto path = entry.absoluteFilePath();
            if (entry.isDir()) {
                if (!isIgnoredDirectory(entry.fileName()) && !boundaries.contains(path.toLower())) {
                    const auto role = path.compare(source, Qt::CaseInsensitive) == 0 ? FolderRole::Sources : folder.role;
                    pending.append({path, role});
                }
                continue;
            }
            appendFile(result, rootDir.relativeFilePath(path), folder.role);
            if (progress && result.all.size() % kProgressInterval == 0) {
                progress->setProgressValue(static_cast<int>(result.all.size()));
            }
        }
    }
    if (progress) {
        progress->setProgressValue(static_cast<int>(result.all.size()));
    }
    for (auto* list : {&result.all, &result.sources, &result.tests}) {
        if (isCancelled(cancel)) {
            return {};
        }
        list->sort(Qt::CaseInsensitive);
    }
    return result;
}

}  // namespace

QStringList scanProjectFiles(const QString& root, int limit, const std::atomic_bool* cancel, const QStringList& excluded) {
    return scanProjectFiles(ProjectLayout(root, excluded), limit, cancel);
}

QStringList scanProjectFiles(const ProjectLayout& layout, int limit, const std::atomic_bool* cancel) {
    return scanFiles(layout, limit, cancel, nullptr).all;
}

const QStringList& FileIndex::files(ProjectScope scope) const {
    switch (scope) {
    case ProjectScope::Sources: return files_.sources;
    case ProjectScope::Tests: return files_.tests;
    case ProjectScope::Project: return files_.all;
    }
    Q_UNREACHABLE();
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
    setLayout(ProjectLayout(root, excluded));
}

void FileIndex::refresh() {
    setLayout(layout_);
}

void FileIndex::setLayout(const ProjectLayout& layout) {
    cancelRunning();
    const bool changedProject = layout_ != layout;
    layout_ = layout;
    ready_ = false;
    // 釋放大量路徑也可能阻塞視窗，交給執行緒池回收。
    // Releasing a large path snapshot can stall the window too.
    if (!files_.all.isEmpty()) {
        QThreadPool::globalInstance()->start([old = std::exchange(files_, ProjectFiles{})]() mutable { old = {}; });
    }
    const auto generation = ++generation_;
    emit rebuilding();
    if (changedProject) {
        emit projectChanged();
    }
    if (layout_.root().isEmpty() || generation != generation_) {
        return;
    }
    cancel_ = std::make_shared<std::atomic_bool>(false);
    watcher_ = new QFutureWatcher<ProjectFiles>(this);
    BackgroundTasks::instance().watch(watcher_, tr("Indexing project files…"), [this, job = watcher_] {
        if (watcher_ == job) {
            cancelRunning();
            emit cancelled();
        }
    }, BackgroundTasks::Progress::Count);
    connect(watcher_, &QFutureWatcher<ProjectFiles>::finished, this, [this, job = watcher_, generation] {
        if (generation != generation_ || watcher_ != job) {
            return;
        }
        files_ = job->result();
        ready_ = true;
        job->deleteLater();
        watcher_ = nullptr;
        emit ready();
    });
    watcher_->setFuture(QtConcurrent::run([layout = layout_, cancel = cancel_](QPromise<ProjectFiles>& promise) {
        promise.setProgressRange(0, kFileLimit);
        promise.addResult(scanFiles(layout, kFileLimit, cancel.get(), &promise));
    }));
}

}  // namespace je
