#include "core/WorkerPools.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QList>
#include <QMutex>
#include <QThreadPool>

#include <utility>

namespace je {

namespace {

constexpr int kShutdownWaitMs = 2000;

QMutex& poolsMutex() {
    static QMutex mutex;
    return mutex;
}

struct WorkerPool {
    QThreadPool* pool;
    PendingWork pending;
};

// 刻意不釋放：行程結束前都可能有人取用 / Deliberately never freed: callers may use it until the process ends.
QList<WorkerPool>& registeredPools() {
    static auto* pools = new QList<WorkerPool>;
    return *pools;
}

// QApplication 解構時呼叫：所有池子共用同一個期限，總等待不超過兩秒
// Called while QApplication is destroyed; every pool shares one deadline, so the total wait stays within two seconds.
void drainPools() {
    QList<WorkerPool> pools;
    {
        QMutexLocker lock(&poolsMutex());
        pools = registeredPools();
    }
    for (const auto& worker : std::as_const(pools)) {
        if (worker.pending == PendingWork::Discard) {
            worker.pool->clear();
        }
    }
    const QDeadlineTimer deadline(kShutdownWaitMs);
    for (const auto& worker : std::as_const(pools)) {
        worker.pool->waitForDone(deadline);
    }
}

}  // namespace

QThreadPool* createWorkerPool(int maxThreads, QThread::Priority priority, PendingWork pending) {
    auto* pool = new QThreadPool;
    pool->setMaxThreadCount(maxThreads);
    pool->setThreadPriority(priority);
    QMutexLocker lock(&poolsMutex());
    if (registeredPools().isEmpty()) {
        qAddPostRoutine(&drainPools);
    }
    registeredPools().append(WorkerPool{pool, pending});
    return pool;
}

}  // namespace je
