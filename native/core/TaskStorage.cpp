#include "core/ProjectTasks.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QTimeZone>

#include <algorithm>

namespace je {
namespace {

constexpr int kVersion = 1;

bool cancelled(const std::atomic_bool* cancel) {
    return cancel && cancel->load(std::memory_order_relaxed);
}

QByteArray quoted(QString field) {
    // 即使 CSV 欄位有加雙引號，試算表仍可能把開頭的符號視為公式。
    // Spreadsheets can interpret a formula prefix even in a quoted CSV field.
    const auto text = QStringView(field).trimmed();
    if (!text.isEmpty() && QStringLiteral("=+-@").contains(text.front())) {
        field.prepend(u'\'');
    }
    return '"' + field.replace(u'"', QStringLiteral("\"\"")).toUtf8() + '"';
}

QByteArray csvRow(const ProjectTask& task, const TimeEntry& entry) {
    const auto state = task.status == TaskStatus::Done ? "done" : task.status == TaskStatus::InProgress ? "in progress" : "open";
    const auto start = QDateTime::fromMSecsSinceEpoch(entry.startedMs, QTimeZone::UTC).toString(Qt::ISODateWithMs);
    const auto source = entry.manual ? "manual" : "timer";
    return quoted(task.title) + ',' + state + ',' + (entry.id.isEmpty() ? QByteArray{} : start.toUtf8())
           + ',' + QByteArray::number(entry.durationMs) + ',' + (entry.id.isEmpty() ? "" : source)
           + ',' + quoted(entry.note) + ',' + QByteArray::number(task.totalMs) + "\r\n";
}

}  // namespace

bool ProjectTasks::parse(const QByteArray& data, const std::atomic_bool* cancel) {
    const auto document = QJsonDocument::fromJson(data).object();
    if (document.value("version").toInt() != kVersion || !document.value("tasks").isArray()) {
        return false;
    }
    const auto rows = document.value("tasks").toArray();
    if (rows.size() > kMaxTasks) {
        return false;
    }
    for (const auto& value : rows) {
        const auto row = value.toObject();
        const NavigationPoint location{row.value("file").toString(), row.value("line").toInt(-1),
                                       row.value("column").toInt(-1)};
        const auto state = static_cast<TaskStatus>(row.value("status").toInt(-1));
        if (cancelled(cancel) || !row.value("file").isString() || !row.value("details").isString()
            || location.line < 0 || location.column < 0 || !row.value("entries").isArray()
            || !add(row.value("id").toString(), row.value("title").toString(), row.value("details").toString(), state, location)
            || !parseEntries(row.value("entries").toArray())) {
            return false;
        }
    }
    return true;
}

QByteArray ProjectTasks::serialize() const {
    QJsonArray tasks;
    for (const auto& task : items_) {
        QJsonArray entries;
        for (const auto& entry : task.entries) {
            entries.append(QJsonObject{{"id", entry.id}, {"started", entry.startedMs}, {"duration", entry.durationMs},
                                       {"manual", entry.manual}, {"note", entry.note}});
        }
        tasks.append(QJsonObject{{"id", task.id}, {"title", task.title}, {"details", task.details},
                                 {"status", static_cast<int>(task.status)}, {"file", task.context.path},
                                 {"line", task.context.line}, {"column", task.context.column}, {"entries", entries}});
    }
    // 不保存執行中旗標。意外中斷後只保留已記錄的工時，不會把離線時間算進去。
    // A restart keeps committed intervals only. Never bill time while the editor was closed.
    return QJsonDocument(QJsonObject{{"version", kVersion}, {"tasks", tasks}}).toJson(QJsonDocument::Compact);
}

ProjectTasks ProjectTasks::load(const QString& path, const std::atomic_bool* cancel) {
    ProjectTasks result;
    QFile file(path);
    if (cancelled(cancel)) {
        result.error_ = tr("Task operation cancelled.");
    } else if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFileBytes) {
            result.error_ = tr("Cannot read the task file or it exceeds 4 MiB.");
        } else {
            const auto bytes = file.read(kMaxFileBytes + 1);
            if (bytes.size() > kMaxFileBytes || file.error() != QFile::NoError || !result.parse(bytes, cancel)) {
                result = {};
                result.error_ = cancelled(cancel) ? tr("Task operation cancelled.")
                                                  : tr("The task file is invalid. Its contents were preserved.");
            }
        }
    }
    return result;
}

ProjectTasks ProjectTasks::update(const QString& path, const Change& change) {
    ProjectTasks result;
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !lock.tryLock()) {
        result.error_ = tr("Cannot lock the task file. Try again.");
        return result;
    }
    // 鎖定後重新載入，避免另一個視窗新增的紀錄被過期的畫面覆蓋。
    // Re-read under the lock so a stale window cannot overwrite entries made in another one.
    result = load(path);
    if (!result.error_.isEmpty()) {
        return result;
    }
    if (!change(result)) {
        result.error_ = tr("Task change rejected. Check the task, its location and the project limits.");
        return result;
    }
    const auto bytes = result.serialize();
    QSaveFile file(path);
    if (bytes.size() > kMaxFileBytes || !file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        result.error_ = tr("Cannot save tasks. Check available space and the 4 MiB limit.");
    }
    return result;
}

QString ProjectTasks::exportCsv(const QString& path, const std::atomic_bool* cancel) const {
    QSaveFile file(path);
    const QByteArray header("Task,Status,Start UTC,Duration ms,Source,Note,Task total ms\r\n");
    if (!file.open(QIODevice::WriteOnly) || file.write(header) != header.size()) {
        return tr("Cannot write the time report.");
    }
    for (const auto& task : items_) {
        const int count = std::max(1, static_cast<int>(task.entries.size()));
        for (int i = 0; i < count; ++i) {
            if (cancelled(cancel)) {
                return tr("Task operation cancelled.");
            }
            const auto bytes = csvRow(task, task.entries.value(i));
            if (file.write(bytes) != bytes.size()) {
                return tr("Cannot write the time report.");
            }
        }
    }
    if (cancelled(cancel)) {
        return tr("Task operation cancelled.");
    }
    return file.commit() ? QString{} : tr("Cannot write the time report.");
}

}  // namespace je
