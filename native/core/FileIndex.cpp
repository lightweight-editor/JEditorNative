#include "core/FileIndex.h"

#include "core/BackgroundTasks.h"
#include "core/LspTypes.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QThreadPool>
#include <QTimeZone>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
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

quint64 stampOf(const QFileInfo& file) {
    return qHashMulti(0, file.lastModified(QTimeZone::UTC).toMSecsSinceEpoch(), file.size());
}

// 清單要排序，標記得跟著一起換位置 / The list gets sorted, and the stamps have to move along.
void sortWithStamps(ProjectFiles& files) {
    QList<std::pair<QString, quint64>> entries;
    entries.reserve(files.all.size());
    for (qsizetype i = 0; i < files.all.size(); ++i) {
        entries.append({std::move(files.all[i]), files.stamps[i]});
    }
    std::sort(entries.begin(), entries.end(),
              [](const auto& left, const auto& right) { return left.first.compare(right.first, Qt::CaseInsensitive) < 0; });
    for (qsizetype i = 0; i < entries.size(); ++i) {
        files.all[i] = std::move(entries[i].first);
        files.stamps[i] = entries[i].second;
    }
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
            result.stamps.append(stampOf(entry));
            if (progress && result.all.size() % kProgressInterval == 0) {
                progress->setProgressValue(static_cast<int>(result.all.size()));
            }
        }
    }
    if (progress) {
        progress->setProgressValue(static_cast<int>(result.all.size()));
    }
    sortWithStamps(result);
    for (auto* list : {&result.sources, &result.tests}) {
        if (isCancelled(cancel)) {
            return {};
        }
        list->sort(Qt::CaseInsensitive);
    }
    return result;
}

}  // namespace

ProjectChanges compareProjectFiles(const ProjectFiles& before, const ProjectFiles& after) {
    ProjectChanges changes;
    QHash<QStringView, quint64> known;
    known.reserve(before.all.size());
    for (qsizetype i = 0; i < before.all.size(); ++i) {
        known.insert(before.all[i], before.stamps.value(i));
    }
    for (qsizetype i = 0; i < after.all.size(); ++i) {
        const auto found = known.constFind(after.all[i]);
        if (found == known.cend()) {
            changes.created.append(after.all[i]);
            continue;
        }
        if (*found != after.stamps.value(i)) {
            changes.changed.append(after.all[i]);
        }
        known.erase(found);
    }
    for (auto left = known.keyBegin(); left != known.keyEnd(); ++left) {
        changes.deleted.append(left->toString());
    }
    changes.deleted.sort(Qt::CaseInsensitive);
    return changes;
}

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
    if (detector_ != nullptr) {
        detector_->disconnect(this);
        detector_->deleteLater();
        detector_ = nullptr;
        // 沒比完的改等下一次 / Those waiting for it wait for the next one instead.
        queued_ = std::exchange(waiting_, {}) + queued_;
    }
}

void FileIndex::release(QList<Waiter> waiters) {
    for (const Waiter& waiter : std::as_const(waiters)) {
        if (waiter.done && (!waiter.hasContext || waiter.context)) {
            waiter.done();
        }
    }
}

void FileIndex::detectChanges(QObject* context, std::function<void()> done) {
    queued_.append({context, context != nullptr, std::move(done)});
    if (layout_.root().isEmpty()) {
        release(std::exchange(queued_, {}));
    } else if (ready_ && detector_ == nullptr) {
        startDetection();
    }
}

void FileIndex::startDetection() {
    waiting_ = std::exchange(queued_, {});
    cancel_ = std::make_shared<std::atomic_bool>(false);
    detector_ = new QFutureWatcher<Detection>(this);
    connect(detector_, &QFutureWatcherBase::finished, this, &FileIndex::finishDetection);
    detector_->setFuture(QtConcurrent::run([layout = layout_, before = files_, cancel = cancel_] {
        Detection result{scanFiles(layout, kFileLimit, cancel.get(), nullptr), {}};
        if (!cancel->load()) {
            result.changes = compareProjectFiles(before, result.files);
        }
        return result;
    }));
}

void FileIndex::finishDetection() {
    auto* finished = std::exchange(detector_, nullptr);
    finished->deleteLater();
    Detection result = finished->future().takeResult();
    const auto waiting = std::exchange(waiting_, {});
    const QPointer<FileIndex> self(this);
    if (!result.changes.isEmpty()) {
        QThreadPool::globalInstance()->start([old = std::exchange(files_, std::move(result.files))]() mutable { old = {}; });
        const bool moved = !result.changes.created.isEmpty() || !result.changes.deleted.isEmpty();
        emit externalChanges(result.changes);
        if (self && moved && ready_) {
            emit ready();
        }
    }
    release(waiting);
    if (self && !queued_.isEmpty() && ready_ && detector_ == nullptr) {
        startDetection();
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
    if (layout_.root().isEmpty()) {
        release(std::exchange(queued_, {}));
        return;
    }
    if (generation != generation_) {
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
        if (!queued_.isEmpty() && ready_ && detector_ == nullptr) {
            startDetection();
        }
    });
    watcher_->setFuture(QtConcurrent::run([layout = layout_, cancel = cancel_](QPromise<ProjectFiles>& promise) {
        promise.setProgressRange(0, kFileLimit);
        promise.addResult(scanFiles(layout, kFileLimit, cancel.get(), &promise));
    }));
}

}  // namespace je
