#pragma once

#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace je {

/// 通知的種類，決定圖示、顏色與泡泡預設會不會自己消失。
/// The kind of a notification: it picks the icon, the colour and whether its balloon hides on its own by default.
enum class NotificationType { Information, Warning, Error };

/// 每個通知群組怎麼出現，像 PyCharm 設定 › 通知的每一列：泡泡、不跳出（只記錄為已讀）、只進工具視窗（未讀）。
/// How each notification group appears, as a row of PyCharm's Settings › Notifications: a balloon, no popup
/// (logged as already read), or the tool window only (unread).
enum class NotificationDisplay { Balloon, NoPopup, ToolWindowOnly };

/// 通知上的一個動作連結 / One action link of a notification.
struct NotificationAction {
    QString label;
    std::function<void()> run;
};

/// 呼叫端要發的一則通知 / A notification as a caller posts it.
struct Notification {
    /// 群組 id：穩定的英文名稱，設定頁用它記住顯示方式 / The group id: a stable English name the settings page
    /// remembers the display by.
    QString group;
    NotificationType type = NotificationType::Information;
    QString title;
    QString content;
    QList<NotificationAction> actions;
    /// 空白時照種類決定：警告與錯誤的泡泡留著等使用者關，資訊的會自己消失
    /// Empty means by type: warning and error balloons stay until the user closes them, information ones hide.
    std::optional<bool> sticky;
};

/// 記錄裡的一則通知；同群組同標題在短時間內再發會合併，count 記次數。
/// A notification in the log; the same group and title posted again shortly after merge, and count keeps the tally.
struct NotificationEntry {
    quint64 id = 0;
    QString group;
    NotificationType type = NotificationType::Information;
    QString title;
    QString content;
    QList<NotificationAction> actions;
    bool sticky = false;
    /// 最後一次發生的時間 / When it last happened.
    QDateTime time;
    int count = 1;
    bool read = false;
};

/// 一次 add 的結果：哪一則、是不是合併進舊的、要不要跳出泡泡。
/// The result of one add: which entry, whether it merged into an older one and whether a balloon should show.
struct NotificationPostResult {
    quint64 id = 0;
    bool coalesced = false;
    bool balloon = false;
};

/// 沒指定時的泡泡是否常駐 / Whether a balloon stays when the caller did not say.
bool resolveSticky(const Notification& notification);

/// 一個視窗這次執行的通知記錄：最新的在前、有上限、合併重複的、算未讀數。
/// One window's notification log for this run: newest first, capped, merging repeats, counting the unread.
class NotificationLog {
public:
    /// 同群組同標題在這段時間內再發就合併 / The same group and title within this time merge.
    static constexpr qint64 kCoalesceMs = 10000;
    static constexpr qsizetype kCapacity = 200;

    explicit NotificationLog(qsizetype capacity = kCapacity) : capacity_(capacity) {}

    NotificationPostResult add(Notification notification, NotificationDisplay display, const QDateTime& now);
    const QList<NotificationEntry>& entries() const { return entries_; }
    const NotificationEntry* find(quint64 id) const;
    int unreadCount() const;
    /// 改了任何一則就回傳 true / True when any entry changed.
    bool markRead(quint64 id);
    bool markAllRead();
    bool remove(quint64 id);
    void clear() { entries_.clear(); }

private:
    qsizetype capacity_;
    quint64 nextId_ = 0;
    QList<NotificationEntry> entries_;
};

/// 工具視窗把通知分成「今天」與「更早」/ The tool window splits notifications into Today and Earlier.
enum class NotificationSection { Today, Earlier };
NotificationSection notificationSection(const QDateTime& time, const QDate& today);

/// 各群組的顯示方式；群組第一次發通知時登記，整個程式共用並存進全域設定。
/// The display of each group; a group registers on its first notification, shared program-wide and kept in the
/// global settings.
class NotificationPolicies {
public:
    /// 沒登記過的群組用泡泡 / An unregistered group uses balloons.
    NotificationDisplay display(const QString& group) const;
    void setDisplay(const QString& group, NotificationDisplay display);
    /// 新登記的群組回傳 true（呼叫端要存檔）/ True for a newly registered group, which the caller saves.
    bool registerGroup(const QString& group);
    /// 依名稱排序 / Sorted by name.
    QStringList groups() const;

    /// 設定檔的格式：每個群組一行「顯示方式 Tab 群組」/ The settings format: one "display<Tab>group" line per group.
    QStringList encode() const;
    static NotificationPolicies decode(const QStringList& lines);

private:
    QHash<QString, NotificationDisplay> displays_;
};

QString notificationDisplayId(NotificationDisplay display);
std::optional<NotificationDisplay> parseNotificationDisplay(const QString& id);

}  // namespace je
