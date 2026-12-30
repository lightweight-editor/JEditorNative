#pragma once

#include "core/ProjectTasks.h"

#include <QElapsedTimer>
#include <QTimer>

#include <memory>

namespace je {

/// 只在編輯器介面執行計時與排程，磁碟及報表工作依序交給背景。
/// Schedule work and measure elapsed time here. All storage and reporting run sequentially off the UI thread.
class TaskTracker final : public QObject {
    Q_OBJECT

public:
    explicit TaskTracker(QObject* parent = nullptr);
    ~TaskTracker() override;

    void setProject(const QString& root);
    void reload();
    void change(ProjectTasks::Change operation);
    void toggle(const QString& id);
    void pause();
    void restore(const NavigationPoint& context);
    void exportCsv(const QString& path);

    QString project() const { return project_; }
    const ProjectTasks& tasks() const { return tasks_; }
    QString runningId() const { return runningId_; }
    bool ready() const { return ready_; }
    bool busy() const { return pending_ != 0; }
    qint64 unsavedMs() const;

signals:
    void changed();
    void busyChanged();
    void timerChanged();
    void message(const QString& text);
    void locationReady(const QString& path, int line, int column);

private:
    struct Result {
        ProjectTasks tasks;
        NavigationPoint point;
        QString text;
        QString timerId;
        qint64 elapsed = 0;
    };
    enum class Job { Load, Change, Time, Export, Restore };
    using Work = std::function<Result(const std::atomic_bool&)>;
    void run(Job job, Work work, const QString& title = {});
    void accept(Job job, const Result& result);
    void checkpoint(bool closing = false);
    void stopClock();
    void invalidate();

    QString project_;
    QString path_;
    ProjectTasks tasks_;
    QTimer tick_;
    QElapsedTimer clock_;
    QString runningId_;
    TimeEntry entry_;
    qint64 savedMs_ = 0;
    int pending_ = 0;
    bool ready_ = false;
    quint64 generation_ = 0;
    std::shared_ptr<std::atomic_bool> cancel_;
};

}  // namespace je
