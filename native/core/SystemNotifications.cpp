#include "core/SystemNotifications.h"

#include <QCoreApplication>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr char kContext[] = "SystemNotifications";
constexpr qint64 kMsPerSecond = 1000;
/// Windows 的系統匣提示最多 127 個字元，超過的部分會被截掉 / Windows truncates a tray tooltip at 127 characters.
constexpr qsizetype kToolTipLimit = 127;

QString text(const char* source) {
    return QCoreApplication::translate(kContext, source);
}

QString seconds(qint64 ms) {
    return QString::number(std::max<qint64>(1, (ms + kMsPerSecond / 2) / kMsPerSecond));
}

SystemNotification describeTests(const SystemEvent& event) {
    SystemNotification note;
    // 和測試面板的背景工作同一個標題 / The same title as the test panel's background task.
    note.title = QCoreApplication::translate("je::TestConsole", "Test %1").arg(event.name);
    if (event.passed + event.failed > 0) {
        note.message = text("%1 passed, %2 failed").arg(event.passed).arg(event.failed);
        note.warning = event.failed > 0;
    } else {
        note.message = event.detail;
        note.warning = true;
    }
    return note;
}

}  // namespace

SystemNotification describeEvent(const SystemEvent& event) {
    SystemNotification note;
    switch (event.kind) {
    case SystemEvent::Kind::RunFinished:
        note.title = QCoreApplication::translate("je::RunConsole", "Run %1").arg(event.name);
        note.message = event.stopped ? text("Process stopped")
                                     : text("Process finished with exit code %1").arg(event.exitCode);
        note.warning = event.stopped || event.exitCode != 0;
        break;
    case SystemEvent::Kind::TestsFinished:
        note = describeTests(event);
        break;
    case SystemEvent::Kind::TaskFinished:
        note.title = event.name;
        note.message = text("Finished after %1 s").arg(seconds(event.durationMs));
        break;
    case SystemEvent::Kind::TaskCancelled:
        note.title = event.name;
        note.message = text("Cancelled after %1 s").arg(seconds(event.durationMs));
        note.warning = true;
        break;
    case SystemEvent::Kind::DebuggerPaused:
        note.title = text("Debugger paused");
        note.message = event.line >= 0 ? QStringLiteral("%1:%2").arg(event.name).arg(event.line + 1) : event.name;
        break;
    case SystemEvent::Kind::AgentWaiting:
    case SystemEvent::Kind::AgentDone:
        // 介面層已經寫好整句話 / The UI layer has written the sentence already.
        note.title = event.name;
        note.message = event.detail;
        break;
    }
    note.kind = event.kind;
    note.origin = event.origin;
    return note;
}

qint64 NotificationThrottle::add(const SystemEvent& event, qint64 nowMs) {
    pending_.append(event);
    return remainingMs(nowMs);
}

qint64 NotificationThrottle::remainingMs(qint64 nowMs) const {
    if (!lastShownMs_) {
        return 0;
    }
    return std::max<qint64>(0, *lastShownMs_ + intervalMs_ - nowMs);
}

std::optional<SystemNotification> NotificationThrottle::take(qint64 nowMs) {
    if (pending_.isEmpty() || remainingMs(nowMs) > 0) {
        return std::nullopt;
    }
    lastShownMs_ = nowMs;
    const QList<SystemEvent> events = std::exchange(pending_, {});
    if (events.size() == 1) {
        return describeEvent(events.first());
    }
    // 合併：每個事件一行，太多時只列前幾個並註明還有幾個
    // Merged: one line per event; when there are too many, list the first few and say how many remain.
    SystemNotification merged;
    QStringList lines;
    for (const SystemEvent& event : events) {
        const SystemNotification note = describeEvent(event);
        merged.warning = merged.warning || note.warning;
        if (lines.size() < kMaxLines) {
            lines.append(QStringLiteral("%1: %2").arg(note.title, note.message));
        }
    }
    if (events.size() > kMaxLines) {
        lines.append(text("…and %1 more").arg(events.size() - kMaxLines));
    }
    merged.title = text("%1 events").arg(events.size());
    merged.message = lines.join(u'\n');
    merged.kind = events.last().kind;
    merged.origin = events.last().origin;
    merged.count = events.size();
    return merged;
}

QList<SystemEvent> LongTaskTracker::update(const QList<BackgroundTasks::Task>& active, qint64 nowMs) {
    QSet<BackgroundTasks::Id> current;
    for (const BackgroundTasks::Task& task : active) {
        current.insert(task.id);
        auto it = seen_.find(task.id);
        if (it == seen_.end()) {
            seen_.insert(task.id, {task.title, nowMs, task.cancelling});
        } else {
            it->title = task.title;
            it->cancelling = it->cancelling || task.cancelling;
        }
    }
    QList<SystemEvent> ended;
    for (auto it = seen_.begin(); it != seen_.end();) {
        if (current.contains(it.key())) {
            ++it;
            continue;
        }
        const qint64 duration = nowMs - it->startedMs;
        if (duration >= thresholdMs_ && !covered_.contains(it->title)) {
            SystemEvent event;
            event.kind = it->cancelling ? SystemEvent::Kind::TaskCancelled : SystemEvent::Kind::TaskFinished;
            event.name = it->title;
            event.durationMs = duration;
            ended.append(event);
        }
        it = seen_.erase(it);
    }
    // 標記只對應到這一輪的變化：執行或測試結束的訊號總在工作清單排隊的更新之前到達
    // A mark only applies to this round of changes: a run or test ending always arrives before the task list's
    // queued update.
    covered_.clear();
    return ended;
}

QStringList trayRecentProjects(const QStringList& pinned, const QStringList& recent, qsizetype limit) {
    QStringList ordered;
    for (const QStringList* list : {&pinned, &recent}) {
        for (const QString& root : *list) {
            if (ordered.size() >= limit) {
                return ordered;
            }
            if (!root.isEmpty() && !ordered.contains(root)) {
                ordered.append(root);
            }
        }
    }
    return ordered;
}

QString trayToolTip(const QStringList& projects, int running) {
    QStringList lines{QStringLiteral("JEditor Native")};
    QStringList named;
    for (const QString& project : projects) {
        if (!project.isEmpty() && !named.contains(project)) {
            named.append(project);
        }
    }
    if (!named.isEmpty()) {
        lines.append(named.join(QStringLiteral(", ")));
    }
    if (running > 0) {
        lines.append(text("Running processes: %1").arg(running));
    }
    QString tip = lines.join(u'\n');
    if (tip.size() > kToolTipLimit) {
        tip = tip.left(kToolTipLimit - 1) + QChar(char16_t{0x2026});
    }
    return tip;
}

}  // namespace je
