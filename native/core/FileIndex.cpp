#include "core/FileIndex.h"

#include "core/BackgroundTasks.h"

#include <QThreadPool>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {

const QStringList& FileIndex::files(ProjectScope scope) const {
    switch (scope) {
    case ProjectScope::Sources: return files_.sources;
    case ProjectScope::Tests: return files_.tests;
    case ProjectScope::Project: return files_.all;
    }
    Q_UNREACHABLE();
}

FileIndex::FileIndex(QObject* parent) : QObject(parent), rest_(new QTimer(this)) {
    rest_->setSingleShot(true);
    connect(rest_, &QTimer::timeout, this, [this] { detectChanges(); });
}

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

void FileIndex::verify() {
    owesFull_ = owesFull_ || !sinceFull_.isValid() || sinceFull_.hasExpired(kTrustMs);
    detectChanges();
}

qint64 FileIndex::restLeft() const {
    // 不到一毫秒也要休息，否則很快的電腦會一直比對 / Less than a millisecond needs a rest as well, or a fast computer would compare all the time.
    const qint64 rest = std::min<qint64>(std::max<qint64>(fullMs_, 1) * kRestFactor, kLongestRestMs);
    return sinceFull_.isValid() ? std::max<qint64>(rest - sinceFull_.elapsed(), 0) : 0;
}

void FileIndex::startDetection() {
    waiting_ = std::exchange(queued_, {});
    const TouchedPaths touched = touched_ ? touched_() : TouchedPaths{{}, true};
    owesFull_ = owesFull_ || touched.isIncomplete;
    const bool isAwaited = std::any_of(waiting_.cbegin(), waiting_.cend(), [](const Waiter& each) { return each.done != nullptr; });
    const bool full = owesFull_ && (isAwaited || restLeft() == 0);
    owesFull_ = owesFull_ && !full;
    if (owesFull_ && !rest_->isActive()) {
        rest_->start(static_cast<int>(restLeft()));
    }
    cancel_ = std::make_shared<std::atomic_bool>(false);
    detector_ = new QFutureWatcher<Detection>(this);
    connect(detector_, &QFutureWatcherBase::finished, this, &FileIndex::finishDetection);
    detector_->setFuture(QtConcurrent::run([layout = layout_, before = files_, cancel = cancel_, paths = touched.paths, full] {
        if (!full) {
            return Detection{updateProjectFiles(layout, before, paths, kFileLimit, cancel.get()), std::nullopt};
        }
        QElapsedTimer timer;
        timer.start();
        Detection result{{scanProject(layout, kFileLimit, cancel.get()), {}}, std::nullopt};
        if (!cancel->load()) {
            result.update.changes = compareProjectFiles(before, result.update.files);
        }
        result.fullMs = timer.elapsed();
        return result;
    }));
}

void FileIndex::finishDetection() {
    auto* finished = std::exchange(detector_, nullptr);
    finished->deleteLater();
    Detection result = finished->future().takeResult();
    if (result.fullMs) {
        fullMs_ = *result.fullMs;
        sinceFull_.start();
        ++fullComparisons_;
    }
    const auto waiting = std::exchange(waiting_, {});
    const QPointer<FileIndex> self(this);
    const ProjectChanges& changes = result.update.changes;
    // 沒用到的清單交給執行緒池放掉，十萬個路徑會讓視窗停一下 / The list that is not kept is freed on the pool, since a hundred thousand
    // paths would stall the window.
    if (!changes.isEmpty()) {
        std::swap(files_, result.update.files);
    }
    QThreadPool::globalInstance()->start([old = std::move(result.update.files)]() mutable { old = {}; });
    if (!changes.isEmpty()) {
        const bool moved = !changes.created.isEmpty() || !changes.deleted.isEmpty();
        emit externalChanges(changes);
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
    owesFull_ = false;
    rest_->stop();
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
    QElapsedTimer started;
    started.start();
    connect(watcher_, &QFutureWatcher<ProjectFiles>::finished, this, [this, job = watcher_, generation, started] {
        if (generation != generation_ || watcher_ != job) {
            return;
        }
        files_ = job->result();
        ready_ = true;
        fullMs_ = started.elapsed();
        sinceFull_.start();
        job->deleteLater();
        watcher_ = nullptr;
        emit ready();
        if (!queued_.isEmpty() && ready_ && detector_ == nullptr) {
            startDetection();
        }
    });
    watcher_->setFuture(QtConcurrent::run([layout = layout_, cancel = cancel_](QPromise<ProjectFiles>& promise) {
        promise.setProgressRange(0, kFileLimit);
        promise.addResult(scanProject(layout, kFileLimit, cancel.get(), [&promise](int count) { promise.setProgressValue(count); }));
    }));
}

}  // namespace je
