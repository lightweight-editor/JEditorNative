#pragma once

#include "core/SystemNotifications.h"
#include "ui/SettingsPage.h"

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPointer>

#include <functional>

class QCheckBox;
class QMainWindow;
class QMenu;
class QSystemTrayIcon;
class QTimer;
class QWidget;

namespace je {

class AgentMonitor;
class DebugSession;
class RunPanel;
class TestsPanel;

/// 主視窗交給系統匣的東西：要聽的面板，以及開工具視窗、開專案的方法。
/// What a main window hands to the tray: the panels to listen to, and how to show a tool window or open a project.
struct TrayWindowHooks {
    RunPanel* run = nullptr;
    TestsPanel* tests = nullptr;
    DebugSession* debug = nullptr;
    QWidget* debugPanel = nullptr;
    std::function<QString()> projectName;
    std::function<void(QWidget*)> showToolWindow;
    std::function<void(const QString&)> openProject;
    AgentMonitor* agents = nullptr;
    std::function<void()> showAgents;
};

/// 系統匣圖示與系統通知，像 PyCharm：整個程式一個，每個主視窗登記一次。視窗不在前景時，執行或測試結束、
/// 長時間的背景工作結束、除錯器停下會發系統通知；沒有系統匣的桌面什麼都不做。
/// The system tray icon and system notifications, as in PyCharm: one for the whole program, and every main window
/// registers once. While the window is not in front, a run or test session ending, a long background task ending
/// or the debugger pausing shows a system notification; desktops without a tray do nothing.
class TrayIcon final : public QObject {
    Q_OBJECT

public:
    static void attach(QMainWindow* window, TrayWindowHooks hooks);
    /// 啟動後就藏在系統匣；沒有系統匣時回傳 false / Start hidden in the tray; false when there is none.
    static bool startHidden(QMainWindow* window);
    /// 重讀設定（設定頁套用時呼叫）/ Read the settings again (the settings page calls it on apply).
    static void applySettings();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Entry {
        int id = 0;
        QPointer<QMainWindow> window;
        TrayWindowHooks hooks;
        /// 是系統匣把它藏起來的（縮到系統匣或「隱藏視窗」）/ The tray hid it (minimized to the tray or Hide Window).
        bool hidden = false;
    };

    explicit TrayIcon(QObject* parent);
    static TrayIcon* instance(bool create);
    void addWindow(QMainWindow* window, TrayWindowHooks hooks);
    void listen(int id, const TrayWindowHooks& hooks);
    void readSettings();
    Entry* entry(int id);
    Entry* primary();
    bool ensureIcon();
    void releaseIcon();
    void buildMenu();
    void fillRecentProjects(QMenu* menu);
    void scheduleToolTip();
    void updateToolTip();
    void post(SystemEvent event);
    void flush();
    void onMessageClicked();
    void restore(Entry& target);
    void restoreAll();
    void showHiddenWindows();
    void toggleWindows();
    Q_SLOT void quit();
    void onTasksChanged();
    void stopForQuit();

    QSystemTrayIcon* icon_ = nullptr;
    QMenu* menu_ = nullptr;
    QTimer* flushTimer_;
    QTimer* transientTimer_;
    QList<Entry> windows_;
    int nextId_ = 0;
    bool showIcon_ = false;
    bool minimizeToTray_ = false;
    bool notify_ = true;
    /// 圖示只是為了送通知才暫時出現 / The icon is shown only for the time a notification needs it.
    bool transient_ = false;
    bool toolTipPending_ = false;
    QElapsedTimer clock_;
    NotificationThrottle throttle_;
    LongTaskTracker tasks_;
    SystemNotification shown_;
};

/// 設定 › 外觀與行為 › 系統設定：系統匣圖示、縮到系統匣、系統通知。
/// Settings › Appearance & Behavior › System Settings: the tray icon, minimizing to the tray, system notifications.
class SystemSettingsPage : public SettingsPage {
public:
    explicit SystemSettingsPage(QWidget* parent = nullptr);
    QString title() const override;
    void apply() override;

private:
    QCheckBox* showIcon_;
    QCheckBox* minimizeToTray_;
    QCheckBox* notify_;
};

}  // namespace je
