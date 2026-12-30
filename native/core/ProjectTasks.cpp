#include "core/ProjectTasks.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QTimeZone>

#include <algorithm>
#include <utility>

namespace je {
namespace {

constexpr int kMaxId = 64;
constexpr int kMaxPath = 2048;
constexpr qint64 kDayMs = 24 * 60 * 60 * 1000;
constexpr qint64 kMaxElapsedMs = 366 * kDayMs;
constexpr int kLastYear = 9999;

bool validId(const QString& id) {
    return !id.isEmpty() && id.size() <= kMaxId && std::all_of(id.begin(), id.end(), [](QChar c) {
        return c.isLetterOrNumber() || c == u'-';
    });
}

bool validLocation(const NavigationPoint& point) {
    const auto& path = point.path;
    return !path.isEmpty() && path.size() <= kMaxPath && !path.contains(QChar::Null)
           && !path.contains(u'\\') && !path.contains(u':') && !path.startsWith(u'/')
           && QDir::cleanPath(path) == path && path != ".." && path != "." && !path.startsWith("../")
           && point.line >= 0 && point.column >= 0;
}

bool validTask(const QString& title, const QString& details, TaskStatus status) {
    return !title.trimmed().isEmpty() && title.size() <= ProjectTasks::kMaxTitle
           && !title.contains(u'\n') && !title.contains(u'\r') && details.size() <= ProjectTasks::kMaxDetails
           && status >= TaskStatus::Open && status <= TaskStatus::Done;
}

bool validEntry(const TimeEntry& entry) {
    return validId(entry.id) && entry.startedMs > 0 && entry.note.size() <= ProjectTasks::kMaxNote
           && entry.durationMs > 0 && entry.durationMs <= (entry.manual ? kDayMs : kMaxElapsedMs)
           && QDateTime::fromMSecsSinceEpoch(entry.startedMs, QTimeZone::UTC).date().year() <= kLastYear;
}

}  // namespace

NavigationPoint captureTaskLocation(const QString& root, const NavigationPoint& absolute) {
    if (root.isEmpty() || !QDir::isAbsolutePath(absolute.path)) {
        return {};
    }
    const NavigationPoint relative{QDir(root).relativeFilePath(absolute.path), absolute.line, absolute.column};
    return resolveTaskLocation(root, relative).path.isEmpty() ? NavigationPoint{} : relative;
}

NavigationPoint resolveTaskLocation(const QString& root, const NavigationPoint& relative) {
    if (root.isEmpty() || !validLocation(relative)) {
        return {};
    }
    // 專案裡的符號連結可能指向別處，檢查解析後的實際路徑。
    // A link inside the project can point outside it. Check the resolved paths too.
    const QFileInfo file(QDir(root).filePath(relative.path));
    const auto actualRoot = QDir(root).canonicalPath();
    const auto actualFile = file.canonicalFilePath();
    if (actualRoot.isEmpty() || actualFile.isEmpty() || !file.isFile()
        || !validLocation({QDir(actualRoot).relativeFilePath(actualFile)})) {
        return {};
    }
    return {file.absoluteFilePath(), relative.line, relative.column};
}

int ProjectTasks::indexOf(const QString& id) const {
    const auto it = std::find_if(items_.cbegin(), items_.cend(), [&](const ProjectTask& task) { return task.id == id; });
    return it == items_.cend() ? -1 : static_cast<int>(it - items_.cbegin());
}

bool ProjectTasks::add(const QString& id, const QString& title, const QString& details, TaskStatus status,
                       const NavigationPoint& context) {
    if (items_.size() >= kMaxTasks || !validId(id) || indexOf(id) >= 0 || !validTask(title, details, status)
        || (!context.path.isEmpty() && !validLocation(context))) {
        return false;
    }
    items_.append({id, title.trimmed(), details, status, context, {}, 0});
    return true;
}

bool ProjectTasks::edit(const QString& id, const QString& title, const QString& details, TaskStatus status) {
    const int index = indexOf(id);
    if (index < 0 || !validTask(title, details, status)) {
        return false;
    }
    auto& item = items_[index];
    item.title = title.trimmed();
    item.details = details;
    item.status = status;
    return true;
}

bool ProjectTasks::setLocation(const QString& id, const NavigationPoint& context) {
    const int index = indexOf(id);
    if (index < 0 || !validLocation(context)) {
        return false;
    }
    items_[index].context = context;
    return true;
}

bool ProjectTasks::record(const QString& id, const TimeEntry& entry) {
    const int index = indexOf(id);
    if (index < 0 || !validEntry(entry) || (!entry.manual && items_.at(index).status == TaskStatus::Done)) {
        return false;
    }
    auto& task = items_[index];
    const auto existing = std::find_if(task.entries.begin(), task.entries.end(),
                                       [&](const TimeEntry& old) { return old.id == entry.id; });
    qint64 added = entry.durationMs;
    if (existing != task.entries.end()) {
        // 同一次計時的檢查點只增加差額，重試不會重複累計。
        // Checkpoints replace the same interval. Retrying one must not count its time twice.
        if (existing->manual || entry.manual || existing->startedMs != entry.startedMs
            || entry.durationMs < existing->durationMs) {
            return false;
        }
        added -= existing->durationMs;
        existing->durationMs = entry.durationMs;
    } else {
        if (entries_ >= kMaxEntries) {
            return false;
        }
        task.entries.append(entry);
        ++entries_;
    }
    if (!entry.manual) {
        task.status = TaskStatus::InProgress;
    }
    task.totalMs += added;
    totalMs_ += added;
    return true;
}

bool ProjectTasks::removeEntry(const QString& id, const QString& entryId) {
    const int index = indexOf(id);
    if (index < 0) {
        return false;
    }
    auto& task = items_[index];
    for (auto it = task.entries.begin(); it != task.entries.end(); ++it) {
        if (it->id == entryId) {
            task.totalMs -= it->durationMs;
            totalMs_ -= it->durationMs;
            task.entries.erase(it);
            --entries_;
            return true;
        }
    }
    return false;
}

bool ProjectTasks::remove(const QString& id) {
    const int index = indexOf(id);
    if (index < 0) {
        return false;
    }
    const auto item = items_.takeAt(index);
    entries_ -= item.entries.size();
    totalMs_ -= item.totalMs;
    return true;
}

bool ProjectTasks::parseEntries(const QJsonArray& rows) {
    if (rows.size() > kMaxEntries - entries_) {
        return false;
    }
    auto& task = items_.last();
    QSet<QString> seen;
    for (const auto& value : rows) {
        const auto row = value.toObject();
        TimeEntry entry{row.value("id").toString(), row.value("started").toInteger(),
                        row.value("duration").toInteger(), row.value("manual").toBool(), row.value("note").toString()};
        if (!row.value("manual").isBool() || !row.value("note").isString() || !validEntry(entry) || seen.contains(entry.id)) {
            return false;
        }
        seen.insert(entry.id);
        task.entries.append(entry);
        task.totalMs += entry.durationMs;
    }
    entries_ += rows.size();
    totalMs_ += task.totalMs;
    return true;
}

}  // namespace je
