#include "core/BackgroundTasks.h"

#include <QFutureWatcher>
#include <QThread>

namespace je {

BackgroundTasks& BackgroundTasks::instance() {
    static BackgroundTasks tasks;
    Q_ASSERT(tasks.thread() == QThread::currentThread());
    return tasks;
}

void BackgroundTasks::notify() {
    if (pending_) {
        return;
    }
    // 同一輪的變更只更新一次，避免回呼重入正在啟動的工作。
    // Coalesce a turn of changes without re-entering an owner as it starts a job.
    pending_ = true;
    QMetaObject::invokeMethod(this, [this] {
        pending_ = false;
        emit changed();
    }, Qt::QueuedConnection);
}

QList<BackgroundTasks::Task> BackgroundTasks::active() const {
    QList<Task> tasks;
    tasks.reserve(entries_.size());
    for (const Entry& entry : entries_) {
        tasks.append(entry.task);
    }
    return tasks;
}

BackgroundTasks::Id BackgroundTasks::start(QObject* owner, const QString& title, std::function<void()> onCancel) {
    Q_ASSERT(owner && owner->thread() == thread() && onCancel);
    const Id id = ++next_;
    const auto destroyed = connect(owner, &QObject::destroyed, this, [this, id] { finish(id); });
    entries_.insert(id, {{id, title}, owner, std::move(onCancel), {destroyed}});
    notify();
    return id;
}

BackgroundTasks::Id BackgroundTasks::watch(QFutureWatcherBase* watcher, const QString& title,
                                           std::function<void()> onCancel, Progress mode) {
    const Id id = start(watcher, title, std::move(onCancel));
    const auto progress = [this, watcher, id, mode] {
        const int first = watcher->progressMinimum();
        update(id, watcher->progressValue() - first, mode == Progress::Count ? 0 : watcher->progressMaximum() - first);
    };
    auto& connections = entries_[id].connections;
    connections.append(connect(watcher, &QFutureWatcherBase::progressRangeChanged, this, progress));
    connections.append(connect(watcher, &QFutureWatcherBase::progressValueChanged, this, progress));
    connections.append(connect(watcher, &QFutureWatcherBase::finished, this, [this, id] { finish(id); }));
    connections.append(connect(watcher, &QFutureWatcherBase::canceled, this, [this, id] { finish(id); }));
    return id;
}

void BackgroundTasks::update(Id id, int done, int total) {
    auto it = entries_.find(id);
    if (it == entries_.end() || (it->task.done == done && it->task.total == total)) {
        return;
    }
    it->task.done = done;
    it->task.total = total;
    notify();
}

void BackgroundTasks::finish(Id id) {
    const auto it = entries_.find(id);
    if (it == entries_.end()) {
        return;
    }
    for (const auto& connection : std::as_const(it->connections)) {
        disconnect(connection);
    }
    entries_.erase(it);
    notify();
}

void BackgroundTasks::cancel(Id id) {
    auto it = entries_.find(id);
    if (it == entries_.end() || !it->owner || it->task.cancelling) {
        return;
    }
    // 取消回呼可同步銷毀 owner，先複製它 / The callback can destroy its owner synchronously. Copy it first.
    it->task.cancelling = true;
    const auto request = it->cancel;
    request();
    if (entries_.contains(id)) {
        notify();
    }
}

}  // namespace je
