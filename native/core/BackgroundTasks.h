#pragma once

#include <QMap>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class QFutureWatcherBase;

namespace je {

/// 在主執行緒登記與取消工作。工作執行緒只透過 QPromise 回報進度。
/// Register and cancel jobs on the main thread. Workers report progress through QPromise.
class BackgroundTasks final : public QObject {
    Q_OBJECT

public:
    using Id = quint64;
    enum class Progress { Fraction, Count };
    struct Task {
        Id id;
        QString title;
        int done = 0;
        int total = 0;
        bool cancelling = false;
    };

    static BackgroundTasks& instance();
    QList<Task> active() const;

    /// owner 銷毀時自動移除；取消請求只送一次，工作結束時呼叫 finish。
    /// Destruction of owner removes the job. Cancellation is delivered once. Call finish on completion.
    Id start(QObject* owner, const QString& title, std::function<void()> onCancel);
    /// 在 setFuture 前呼叫，完成或取消時自動移除 / Call before setFuture. Retires on finish or cancellation.
    Id watch(QFutureWatcherBase* watcher, const QString& title, std::function<void()> onCancel,
             Progress progress = Progress::Fraction);
    void update(Id id, int done, int total);
    void finish(Id id);
    void cancel(Id id);

signals:
    void changed();

private:
    BackgroundTasks() = default;
    void notify();
    bool pending_ = false;
    struct Entry {
        Task task;
        QPointer<QObject> owner;
        std::function<void()> cancel;
        QList<QMetaObject::Connection> connections;
    };
    QMap<Id, Entry> entries_;
    Id next_ = 0;
};

}  // namespace je
