#pragma once

#include "core/NavigationHistory.h"

#include <QCoreApplication>

#include <atomic>
#include <functional>

namespace je {

enum class TaskStatus { Open, InProgress, Done };

struct TimeEntry {
    QString id;
    qint64 startedMs = 0;
    qint64 durationMs = 0;
    bool manual = false;
    QString note;
};

struct ProjectTask {
    QString id;
    QString title;
    QString details;
    TaskStatus status = TaskStatus::Open;
    NavigationPoint context;
    QList<TimeEntry> entries;
    qint64 totalMs = 0;
};

/// 只保存專案內的相對路徑，讀回時重新檢查檔案位置。
/// Store only project-relative paths. Recheck the file on restore.
NavigationPoint captureTaskLocation(const QString& root, const NavigationPoint& absolute);
NavigationPoint resolveTaskLocation(const QString& root, const NavigationPoint& relative);

class ProjectTasks {
    Q_DECLARE_TR_FUNCTIONS(ProjectTasks)

public:
    using Change = std::function<bool(ProjectTasks&)>;
    static constexpr int kMaxTitle = 160;
    static constexpr int kMaxDetails = 2048;
    static constexpr int kMaxNote = 256;
    static constexpr int kMaxFileBytes = 4 * 1024 * 1024;
    static constexpr int kMaxTasks = 512;
    static constexpr int kMaxEntries = 8192;

    static ProjectTasks load(const QString& path, const std::atomic_bool* cancel = nullptr);
    static ProjectTasks update(const QString& path, const Change& change);
    QString exportCsv(const QString& path, const std::atomic_bool* cancel = nullptr) const;

    const QList<ProjectTask>& items() const { return items_; }
    qint64 totalMs() const { return totalMs_; }
    QString error() const { return error_; }
    int indexOf(const QString& id) const;
    bool add(const QString& id, const QString& title, const QString& details, TaskStatus status,
             const NavigationPoint& context = {});
    bool edit(const QString& id, const QString& title, const QString& details, TaskStatus status);
    bool setLocation(const QString& id, const NavigationPoint& context);
    bool record(const QString& id, const TimeEntry& entry);
    bool removeEntry(const QString& id, const QString& entryId);
    bool remove(const QString& id);

private:
    bool parseEntries(const QJsonArray& rows);
    bool parse(const QByteArray& data, const std::atomic_bool* cancel);
    QByteArray serialize() const;

    QList<ProjectTask> items_;
    QString error_;
    qint64 totalMs_ = 0;
    qsizetype entries_ = 0;
};

}  // namespace je
