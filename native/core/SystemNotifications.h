#pragma once

#include "core/BackgroundTasks.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// 視窗不在前景時值得用系統通知告訴使用者的事：執行或測試結束、長時間的背景工作結束、除錯器停下，以及 AI 代理在等你或做完了。
/// What is worth a system notification while the window is not in front: a run or test session ending, a long
/// background task ending, the debugger pausing, and an AI agent that needs you or is done.
struct SystemEvent {
    enum class Kind { RunFinished, TestsFinished, TaskFinished, TaskCancelled, DebuggerPaused, AgentWaiting, AgentDone };
    Kind kind = Kind::RunFinished;
    /// 執行設定、測試工作階段、背景工作的名稱，或除錯器停下的檔名 / The run configuration, test session or task
    /// name, or the file the debugger stopped in.
    QString name;
    int exitCode = 0;
    /// 程式被停掉或當掉，沒有正常結束 / The program was stopped or crashed instead of ending normally.
    bool stopped = false;
    int passed = 0;
    /// 失敗加上錯誤 / Failures plus errors.
    int failed = 0;
    /// 測試沒有結果時的摘要（例如「已停止」）/ The summary when tests produced no results (such as "Stopped").
    QString detail;
    /// 除錯器停下的行，從 0 起算 / The line the debugger stopped at, 0-based.
    int line = -1;
    qint64 durationMs = 0;
    /// 事件來自哪個視窗（由介面層編號）/ Which window the event came from, numbered by the UI layer.
    int origin = 0;
};

/// 一則要顯示的系統通知；kind 與 origin 是最後一個事件的，點通知時打開它對應的工具視窗。
/// One system notification to show; kind and origin are the last event's, so a click opens its tool window.
struct SystemNotification {
    QString title;
    QString message;
    bool warning = false;
    SystemEvent::Kind kind = SystemEvent::Kind::RunFinished;
    int origin = 0;
    qsizetype count = 1;
};

/// 一個事件的通知文字 / The notification text of one event.
SystemNotification describeEvent(const SystemEvent& event);

/// 節流與合併：兩則通知至少相隔 intervalMs，期間到達的事件合成一則，不會連珠炮地跳出來。
/// Rate limiting and coalescing: two notifications are at least intervalMs apart, and events arriving in between
/// merge into one, so notifications never pop up in a burst.
class NotificationThrottle {
public:
    static constexpr qint64 kIntervalMs = 3000;
    /// 合併後的通知最多列幾個事件，其餘只算數量 / How many events a merged notification lists; the rest are counted.
    static constexpr qsizetype kMaxLines = 4;

    explicit NotificationThrottle(qint64 intervalMs = kIntervalMs) : intervalMs_(intervalMs) {}

    /// 加入事件，回傳還要等幾毫秒才能送出（0 表示現在就可以）/ Add an event; returns how many milliseconds remain
    /// before a notification may be shown (0 means now).
    qint64 add(const SystemEvent& event, qint64 nowMs);
    /// 時間到了就取出合併後的通知；沒有事件或還沒到時間時為空 / The merged notification once it is due; empty when
    /// nothing is pending or it is too early.
    std::optional<SystemNotification> take(qint64 nowMs);
    bool hasPending() const { return !pending_.isEmpty(); }
    qint64 remainingMs(qint64 nowMs) const;

private:
    qint64 intervalMs_;
    std::optional<qint64> lastShownMs_;
    QList<SystemEvent> pending_;
};

/// 從背景工作清單的變化找出跑了夠久才結束的工作；執行與測試自己會發通知，標記成 covered 的標題不重複通知。
/// Finds background tasks that ran long enough before ending, from the changes of the task list; runs and tests
/// notify on their own, so titles marked covered are not notified twice.
class LongTaskTracker {
public:
    static constexpr qint64 kLongTaskMs = 10000;

    explicit LongTaskTracker(qint64 thresholdMs = kLongTaskMs) : thresholdMs_(thresholdMs) {}

    /// 下一次 update 時略過這個標題的工作 / Skip a task with this title at the next update.
    void cover(const QString& title) { covered_.insert(title); }
    /// 比對目前的工作，回傳剛結束的長工作 / Compare with the current tasks; returns the long tasks that just ended.
    QList<SystemEvent> update(const QList<BackgroundTasks::Task>& active, qint64 nowMs);

private:
    struct Seen {
        QString title;
        qint64 startedMs = 0;
        bool cancelling = false;
    };
    qint64 thresholdMs_;
    QHash<BackgroundTasks::Id, Seen> seen_;
    QSet<QString> covered_;
};

/// 系統匣的最近專案：釘選的在前，其餘照最近使用的順序，不重複，最多 limit 個（和歡迎畫面同一個順序）。
/// The tray's recent projects: pinned first, then by most recent use, without duplicates and at most limit
/// (the welcome screen's order).
QStringList trayRecentProjects(const QStringList& pinned, const QStringList& recent, qsizetype limit);

/// 系統匣的提示：開著的專案與正在跑的程式數 / The tray tooltip: the open projects and the running process count.
QString trayToolTip(const QStringList& projects, int running);

}  // namespace je
