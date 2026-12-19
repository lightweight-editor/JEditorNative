#pragma once

#include "ui/SettingsPage.h"

#include <QHash>
#include <QPointer>
#include <QToolButton>
#include <QWidget>

class QComboBox;
class QTextBrowser;
class QUrl;

namespace je {

class NotificationCenter;
struct NotificationEntry;

/// Notifications 工具視窗：這次執行的通知，分成「今天」與「更早」，有時間、圖示、標題、內文與動作連結。
/// 打開時全部算讀過；粗體的標題是上次看之後才來的。
/// The Notifications tool window: this run's notifications in Today and Earlier, with time, icon, title, content and
/// action links. Opening it marks everything read; bold titles arrived since the last look.
class NotificationsPanel final : public QWidget {
    Q_OBJECT

public:
    NotificationsPanel(NotificationCenter* center, QWidget* parent = nullptr);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void onChanged();
    void render();
    void onLink(const QUrl& link);
    QString entryHtml(const NotificationEntry& entry) const;

    QPointer<NotificationCenter> center_;
    QTextBrowser* view_;
    bool dirty_ = true;
    /// 打開時標成已讀不要馬上重畫，粗體才看得到 / Marking read on opening does not re-render at once, so the bold
    /// titles stay visible.
    bool holdRender_ = false;
};

/// 狀態列最右邊的鈴鐺：有未讀通知時亮起並顯示數量，按下開關 Notifications 工具視窗。
/// The bell at the right end of the status bar: it lights up with the unread count, and a click toggles the
/// Notifications tool window.
class NotificationBell final : public QToolButton {
    Q_OBJECT

public:
    NotificationBell(NotificationCenter* center, QWidget* parent = nullptr);

private:
    void refresh();

    QPointer<NotificationCenter> center_;
};

/// 設定 › 外觀與行為 › 通知：每個群組要跳泡泡、不跳出，還是只進工具視窗；群組在第一次發通知時出現。
/// Settings › Appearance & Behavior › Notifications: whether each group shows a balloon, no popup, or only goes to the
/// tool window; a group appears once it first posts.
class NotificationsSettingsPage final : public SettingsPage {
    Q_OBJECT

public:
    explicit NotificationsSettingsPage(QWidget* parent = nullptr);
    QString title() const override;
    void apply() override;

private:
    QHash<QString, QComboBox*> choices_;
};

}  // namespace je
