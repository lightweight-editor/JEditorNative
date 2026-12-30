#include "core/TaskTracker.h"

#include "core/BackgroundTasks.h"
#include "core/Settings.h"
#include "core/WorkerPools.h"

#include <QDateTime>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QPointer>
#include <QThreadPool>
#include <QUuid>
#include <QtConcurrentRun>

#include <algorithm>
#include <utility>

namespace je {
namespace {

constexpr int kSecondMs = 1000;
constexpr int kCheckpointMs = 15 * kSecondMs;

QPointer<TaskTracker> activeTimer;

QThreadPool* pool() {
    // 專案切換後的重新讀取不能超前剛送出的最後一次工時寫入。
    // A reload after a project switch must follow the last queued time entry.
    static QThreadPool* const instance = createWorkerPool(1, QThread::InheritPriority, PendingWork::Finish);
    return instance;
}

}  // namespace

TaskTracker::TaskTracker(QObject* parent) : QObject(parent) {
    tick_.setTimerType(Qt::PreciseTimer);
    connect(&tick_, &QTimer::timeout, this, [this] {
        emit timerChanged();
        if (!busy() && unsavedMs() >= kCheckpointMs) {
            checkpoint();
        }
    });
}

TaskTracker::~TaskTracker() {
    invalidate();
    if (!runningId_.isEmpty()) {
        checkpoint(true);
    }
}

void TaskTracker::invalidate() {
    ++generation_;
    pending_ = 0;
    if (cancel_) {
        cancel_->store(true);
        cancel_.reset();
    }
}

void TaskTracker::setProject(const QString& root) {
    if (project_ == root) {
        return;
    }
    pause();
    invalidate();
    ready_ = false;
    project_ = root;
    path_.clear();
    tasks_ = {};
    emit changed();
    reload();
}

void TaskTracker::reload() {
    if (busy() || project_.isEmpty()) {
        return;
    }
    pause();
    run(Job::Load, [root = project_](const std::atomic_bool& cancelled) {
        Result result;
        result.text = configDirectory() + "/tasks/" + projectGroup(root) + ".json";
        result.tasks = ProjectTasks::load(result.text, &cancelled);
        return result;
    }, tr("Loading project tasks…"));
}

void TaskTracker::change(ProjectTasks::Change operation) {
    if (!ready_) {
        return;
    }
    run(Job::Change, [path = path_, change = std::move(operation)](const std::atomic_bool&) {
        Result result;
        result.tasks = ProjectTasks::update(path, change);
        return result;
    });
}

qint64 TaskTracker::unsavedMs() const {
    return runningId_.isEmpty() ? 0 : std::max<qint64>(0, clock_.elapsed() - savedMs_);
}

void TaskTracker::toggle(const QString& id) {
    const int index = tasks_.indexOf(id);
    if (!ready_ || index < 0 || tasks_.items().at(index).status == TaskStatus::Done) {
        return;
    }
    if (runningId_ == id) {
        pause();
        return;
    }
    if (activeTimer) {
        activeTimer->pause();
    }
    activeTimer = this;
    runningId_ = id;
    entry_ = {QUuid::createUuid().toString(QUuid::WithoutBraces), QDateTime::currentMSecsSinceEpoch(), 0, false, {}};
    savedMs_ = 0;
    clock_.start();
    tick_.start(kSecondMs);
    checkpoint();
    emit timerChanged();
}

void TaskTracker::pause() {
    if (!runningId_.isEmpty()) {
        checkpoint();
        stopClock();
    }
}

void TaskTracker::stopClock() {
    tick_.stop();
    if (activeTimer == this) {
        activeTimer.clear();
    }
    runningId_.clear();
    entry_ = {};
    savedMs_ = 0;
    emit timerChanged();
}

void TaskTracker::checkpoint(bool closing) {
    entry_.durationMs = std::max<qint64>(1, clock_.elapsed());
    const auto save = [id = runningId_, entry = entry_, path = path_] {
        return ProjectTasks::update(path, [&](ProjectTasks& tasks) { return tasks.record(id, entry); });
    };
    if (closing) {
        // 視窗銷毀時仍需提交最後一段時間，背景工作不捕捉任何元件。
        // Finish the final interval after the window goes away without capturing a widget.
        pool()->start([save] { save(); });
        return;
    }
    run(Job::Time, [save, entry = entry_](const std::atomic_bool&) {
        Result result;
        result.tasks = save();
        result.timerId = entry.id;
        result.elapsed = entry.durationMs;
        return result;
    });
}

void TaskTracker::restore(const NavigationPoint& context) {
    if (!ready_ || busy()) {
        return;
    }
    run(Job::Restore, [root = project_, context](const std::atomic_bool& cancelled) {
        Result result;
        if (!cancelled.load()) {
            result.point = resolveTaskLocation(root, context);
        }
        return result;
    }, tr("Checking task location…"));
}

void TaskTracker::exportCsv(const QString& path) {
    if (!ready_ || busy() || path.isEmpty()) {
        return;
    }
    auto entry = entry_;
    if (!runningId_.isEmpty()) {
        entry.durationMs = std::max<qint64>(1, clock_.elapsed());
    }
    run(Job::Export, [snapshot = tasks_, id = runningId_, entry, path, storage = path_](const std::atomic_bool& cancelled) mutable {
        Result result;
        if (!id.isEmpty()) {
            snapshot.record(id, entry);
        }
        result.text = QFileInfo(path) == QFileInfo(storage) ? tr("Choose a separate CSV file.")
                                                           : snapshot.exportCsv(path, &cancelled);
        return result;
    }, tr("Exporting time report…"));
}

void TaskTracker::run(Job job, Work work, const QString& title) {
    auto* watcher = new QFutureWatcher<Result>(this);
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    if (!title.isEmpty()) {
        cancel_ = cancel;
        BackgroundTasks::instance().watch(watcher, title, [cancel] { cancel->store(true); });
    }
    ++pending_;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, job, cancel, generation = generation_] {
        watcher->deleteLater();
        if (generation != generation_) {
            return;
        }
        --pending_;
        if (cancel == cancel_) {
            cancel_.reset();
        }
        if (cancel->load()) {
            emit message(tr("Task operation cancelled."));
        } else {
            accept(job, watcher->result());
        }
        emit busyChanged();
    });
    watcher->setFuture(QtConcurrent::run(pool(), [work = std::move(work), cancel] { return work(*cancel); }));
    emit busyChanged();
}

void TaskTracker::accept(Job job, const Result& result) {
    if (job == Job::Restore) {
        if (result.point.path.isEmpty()) {
            emit message(tr("The saved file is missing or outside this project."));
        } else {
            emit locationReady(result.point.path, result.point.line, result.point.column);
        }
        return;
    }
    if (job == Job::Export) {
        emit message(result.text.isEmpty() ? tr("Time report exported.") : result.text);
        return;
    }
    if (!result.tasks.error().isEmpty()) {
        if (job == Job::Time && result.timerId == entry_.id) {
            stopClock();
        }
        emit message(result.tasks.error());
        return;
    }
    if (job == Job::Load) {
        path_ = result.text;
        ready_ = true;
    }
    if (job == Job::Time && result.timerId == entry_.id) {
        savedMs_ = result.elapsed;
    }
    tasks_ = result.tasks;
    emit changed();
}

}  // namespace je
