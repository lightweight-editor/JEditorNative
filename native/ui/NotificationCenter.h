#pragma once

#include "core/Notifications.h"

#include <QFrame>
#include <QIcon>
#include <QList>
#include <QObject>
#include <QPointer>

class QLabel;
class QStyle;
class QTimer;

namespace je {

/// 通知種類的圖示 / The icon of a notification type.
QIcon notificationIcon(NotificationType type, const QStyle* style);

/// 主視窗右下角、狀態列上方的通知泡泡：不搶焦點，滑鼠停在上面時不會消失。
/// A notification balloon at the bottom right of the main window, above the status bar: it never takes focus and
/// does not hide while the mouse rests on it.
class NotificationBalloon final : public QFrame {
    Q_OBJECT

public:
    /// 資訊泡泡多久後自己消失 / How long an information balloon stays before hiding on its own.
    static constexpr int kHideMs = 8000;

    NotificationBalloon(const NotificationEntry& entry, QWidget* parent);
    quint64 id() const { return id_; }
    /// 合併了新的一次時更新內容並重新計時 / Refresh the content and restart the clock when a repeat merged in.
    void setEntry(const NotificationEntry& entry);

signals:
    void closeRequested(quint64 id, bool read);
    void actionRequested(quint64 id, int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void restartClock();

    quint64 id_ = 0;
    NotificationType type_ = NotificationType::Information;
    bool sticky_ = false;
    QLabel* icon_;
    QLabel* title_;
    QLabel* content_;
    QLabel* actions_;
    QTimer* hideTimer_;
};

/// 一個主視窗的通知中心，像 PyCharm 的 Notifications：記錄這次執行的通知、合併重複的、跳出泡泡（最多三個）、
/// 算未讀數。各功能用 post(context, …) 發通知，context 是視窗裡的任何物件；找不到通知中心時回傳 false，
/// 呼叫端照舊用狀態列。
/// A main window's notification centre, as PyCharm's Notifications: it logs this run's notifications, merges
/// repeats, shows balloons (at most three) and counts the unread. Features post with post(context, …), where context
/// is any object in the window; without a centre it returns false and the caller keeps using the status bar.
class NotificationCenter final : public QObject {
    Q_OBJECT

public:
    static constexpr qsizetype kMaxBalloons = 3;

    explicit NotificationCenter(QWidget* window);

    /// context 所在視窗的通知中心 / The notification centre of the window context lives in.
    static NotificationCenter* of(const QObject* context);
    static bool post(const QObject* context, Notification notification);
    quint64 post(Notification notification);

    const NotificationLog& log() const { return log_; }
    int unreadCount() const { return log_.unreadCount(); }
    void markRead(quint64 id);
    void markAllRead();
    void clear();
    /// 執行一則通知的動作；動作做完通知就算讀過 / Run an action of a notification, which then counts as read.
    void runAction(quint64 id, int index);

    /// 簡報與禪模式裡不跳泡泡，通知照樣記錄 / Presentation and Zen modes show no balloons; notifications are still
    /// logged.
    void setQuiet(bool quiet);
    bool quiet() const { return quiet_; }
    QList<NotificationBalloon*> balloons() const;

    /// 整個程式共用的群組顯示方式，第一次用時從設定讀 / The program-wide group displays, read from the settings on
    /// first use.
    static NotificationPolicies& policies();
    static void savePolicies();
    /// 群組在介面上的名稱 / The name of a group on screen.
    static QString groupName(const QString& group);

signals:
    void changed();
    void unreadChanged(int count);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void showBalloon(const NotificationEntry& entry);
    void closeBalloon(quint64 id);
    void discardBalloons();
    void layoutBalloons();
    void notifyChanged();

    QWidget* window_;
    NotificationLog log_;
    QList<QPointer<NotificationBalloon>> balloons_;
    bool quiet_ = false;
    int lastUnread_ = 0;
};

}  // namespace je
