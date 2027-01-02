#include "ui/TrayIcon.h"

#include "core/BackgroundTasks.h"
#include "core/Settings.h"
#include "ui/AgentMonitor.h"
#include "ui/DebugSession.h"
#include "ui/RunPanel.h"
#include "ui/TestsPanel.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QGroupBox>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>
#include <utility>

namespace je {

namespace {

// 整個程式共用，不分專案（PyCharm 也是全域設定）/ Program-wide, never per project (global in PyCharm too).
constexpr char kShowIconKey[] = "appearance/trayIcon";
constexpr char kMinimizeToTrayKey[] = "appearance/minimizeToTray";
constexpr char kNotificationsKey[] = "appearance/systemNotifications";
/// 系統匣的最近專案數，和歡迎畫面一樣 / The tray's recent project count, as on the welcome screen.
constexpr qsizetype kRecentLimit = 10;
/// 通知停留的上限；Windows 依系統設定決定實際時間 / The longest a notification stays; Windows applies its own
/// setting on top.
constexpr int kMessageMs = 10000;
/// 只為了通知出現的圖示，通知送出後留多久讓使用者點 / How long an icon shown only for a notification stays so the
/// user can click the notification.
constexpr int kTransientMs = 15000;

/// 使用者正在看這個視窗（或它的對話框）/ The user is looking at this window or one of its dialogs.
bool inFront(const QWidget* window) {
    for (const QWidget* active = QApplication::activeWindow(); active != nullptr; active = active->parentWidget()) {
        if (active == window) {
            return true;
        }
    }
    return false;
}

}  // namespace

TrayIcon::TrayIcon(QObject* parent)
    : QObject(parent), flushTimer_(new QTimer(this)), transientTimer_(new QTimer(this)) {
    clock_.start();
    // 單次計時器只在有通知等著合併時才跑，不輪詢 / Single-shot timers run only while a notification waits; no polling.
    flushTimer_->setSingleShot(true);
    transientTimer_->setSingleShot(true);
    transientTimer_->setInterval(kTransientMs);
    connect(flushTimer_, &QTimer::timeout, this, &TrayIcon::flush);
    connect(transientTimer_, &QTimer::timeout, this, [this] {
        transient_ = false;
        if (!showIcon_) {
            releaseIcon();
        }
    });
    connect(&BackgroundTasks::instance(), &BackgroundTasks::changed, this, &TrayIcon::onTasksChanged);
    // 圖示要在 QApplication 拆掉之前移除 / The icon must go before QApplication is torn down.
    connect(qApp, &QCoreApplication::aboutToQuit, this, &TrayIcon::stopForQuit);
    readSettings();
}

TrayIcon* TrayIcon::instance(bool create) {
    static QPointer<TrayIcon> tray;
    if (!tray && create && qApp != nullptr) {
        tray = new TrayIcon(qApp);
    }
    return tray;
}

void TrayIcon::attach(QMainWindow* window, TrayWindowHooks hooks) {
    if (TrayIcon* tray = instance(true)) {
        tray->addWindow(window, std::move(hooks));
    }
}

bool TrayIcon::startHidden(QMainWindow* window) {
    TrayIcon* tray = instance(true);
    if (tray == nullptr) {
        return false;
    }
    const auto found = std::find_if(tray->windows_.begin(), tray->windows_.end(), [window](const Entry& item) { return item.window == window; });
    if (found == tray->windows_.end() || !tray->ensureIcon()) {
        return false;
    }
    // 即使設定沒開圖示也要留著，否則這個視窗叫不出來 / The icon stays even when the setting is off, or the window could never appear.
    tray->showIcon_ = true;
    found->hidden = true;
    return true;
}

void TrayIcon::applySettings() {
    TrayIcon* tray = instance(false);
    if (tray == nullptr) {
        return;
    }
    tray->readSettings();
    if (tray->showIcon_) {
        tray->ensureIcon();
        tray->scheduleToolTip();
        return;
    }
    // 沒有圖示就沒辦法叫回藏起來的視窗 / Without the icon, hidden windows could never come back.
    tray->showHiddenWindows();
    if (!tray->transient_) {
        tray->releaseIcon();
    }
}

void TrayIcon::readSettings() {
    const std::unique_ptr<QSettings> settings = openSettings();
    showIcon_ = settings->value(kShowIconKey, false).toBool() && QSystemTrayIcon::isSystemTrayAvailable();
    minimizeToTray_ = settings->value(kMinimizeToTrayKey, false).toBool();
    notify_ = settings->value(kNotificationsKey, true).toBool();
}

void TrayIcon::stopForQuit() {
    showIcon_ = false;
    notify_ = false;
    flushTimer_->stop();
    transientTimer_->stop();
    // 事件迴圈已經結束，不在圖示的訊號裡，可以直接刪 / The event loop has ended and no icon signal is running, so
    // deletion can be immediate.
    delete icon_;
    icon_ = nullptr;
    delete menu_;
    menu_ = nullptr;
}

void TrayIcon::addWindow(QMainWindow* window, TrayWindowHooks hooks) {
    const int id = ++nextId_;
    listen(id, hooks);
    windows_.append({id, window, std::move(hooks)});
    window->installEventFilter(this);
    connect(window, &QObject::destroyed, this, [this, id] {
        windows_.removeIf([id](const Entry& item) { return item.id == id; });
        scheduleToolTip();
    });
    if (showIcon_) {
        ensureIcon();
    }
    scheduleToolTip();
}

void TrayIcon::listen(int id, const TrayWindowHooks& hooks) {
    // 標記要立刻做：背景工作清單排隊的更新會比這裡的通知先到。通知本身排隊處理，視窗拆掉途中送出的訊號輪到時，
    // 視窗已經不在清單裡。
    // Marks are made at once, since the task list's queued update arrives before the notification. Notifications
    // themselves are queued, so a signal sent while a window is torn down finds it gone from the list.
    constexpr auto queued = Qt::QueuedConnection;
    using Kind = SystemEvent::Kind;
    if (hooks.run != nullptr) {
        connect(hooks.run, &RunPanel::runEnded, this, [this](const QString& title) {
            tasks_.cover(QCoreApplication::translate("je::RunConsole", "Run %1").arg(title));
        });
        connect(hooks.run, &RunPanel::runEnded, this, [this, id](const QString& title, int exitCode, bool crashed) {
            post({.kind = Kind::RunFinished, .name = title, .exitCode = exitCode, .stopped = crashed, .origin = id});
        }, queued);
        connect(hooks.run, &RunPanel::runningChanged, this, &TrayIcon::scheduleToolTip);
    }
    if (hooks.tests != nullptr) {
        connect(hooks.tests, &TestsPanel::sessionEnded, this, [this](const QString& title) {
            tasks_.cover(QCoreApplication::translate("je::TestConsole", "Test %1").arg(title));
        });
        connect(hooks.tests, &TestsPanel::sessionEnded, this,
                [this, id](const QString& title, int passed, int failed, const QString& summary) {
            post({.kind = Kind::TestsFinished, .name = title, .passed = passed, .failed = failed, .detail = summary,
                  .origin = id});
        }, queued);
        connect(hooks.tests, &TestsPanel::runningChanged, this, &TrayIcon::scheduleToolTip);
    }
    if (hooks.debug != nullptr) {
        connect(hooks.debug, &DebugSession::locationReached, this, [this, id](const QString& path, int line) {
            post({.kind = Kind::DebuggerPaused, .name = QFileInfo(path).fileName(), .line = line, .origin = id});
        }, queued);
        connect(hooks.debug, &DebugSession::stateChanged, this, &TrayIcon::scheduleToolTip);
    }
    if (hooks.agents != nullptr) {
        connect(hooks.agents, &AgentMonitor::attention, this, [this, id, project = hooks.projectName](const AgentSession& agent) {
            const Kind kind = agent.phase == AgentSession::Phase::Done ? Kind::AgentDone : Kind::AgentWaiting;
            post({.kind = kind, .name = agentText(agent), .detail = agent.message.isEmpty() && project ? project() : agent.message, .origin = id});
        }, queued);
    }
}

TrayIcon::Entry* TrayIcon::entry(int id) {
    for (Entry& item : windows_) {
        if (item.id == id && item.window) {
            return &item;
        }
    }
    return nullptr;
}

TrayIcon::Entry* TrayIcon::primary() {
    // 清單照最近啟用的順序排 / The list is kept in order of most recent activation.
    for (Entry& item : windows_) {
        if (item.window) {
            return &item;
        }
    }
    return nullptr;
}

bool TrayIcon::ensureIcon() {
    if (icon_ != nullptr) {
        return true;
    }
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        return false;
    }
    icon_ = new QSystemTrayIcon(QApplication::windowIcon(), this);
    buildMenu();
    icon_->setContextMenu(menu_);
    connect(icon_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::DoubleClick) {
            restoreAll();
        }
    });
    connect(icon_, &QSystemTrayIcon::messageClicked, this, &TrayIcon::onMessageClicked);
    updateToolTip();
    icon_->show();
    return true;
}

void TrayIcon::releaseIcon() {
    if (icon_ == nullptr) {
        return;
    }
    // 可能正從圖示或選單自己的訊號裡呼叫，所以延後刪除 / This may run inside the icon's or the menu's own signal,
    // so deletion is deferred.
    icon_->hide();
    icon_->deleteLater();
    icon_ = nullptr;
    menu_->deleteLater();
    menu_ = nullptr;
}

void TrayIcon::buildMenu() {
    menu_ = new QMenu;
    QAction* toggle = menu_->addAction(tr("Hide Window"), this, &TrayIcon::toggleWindows);
    QMenu* recent = menu_->addMenu(tr("Recent Projects"));
    recent->setToolTipsVisible(true);
    menu_->addSeparator();
    menu_->addAction(tr("Quit"), this, &TrayIcon::quit);
    connect(menu_, &QMenu::aboutToShow, this, [this, toggle, recent] {
        const bool shown = std::any_of(windows_.cbegin(), windows_.cend(), [](const Entry& item) {
            return item.window && item.window->isVisible() && !item.window->isMinimized();
        });
        toggle->setText(shown ? tr("Hide Window") : tr("Show Window"));
        fillRecentProjects(recent);
    });
}

void TrayIcon::fillRecentProjects(QMenu* menu) {
    menu->clear();
    const std::unique_ptr<QSettings> settings = openSettings();
    // 和歡迎畫面一樣不碰磁碟：資料夾不在時由開專案的流程回報 / Like the welcome screen, the disk is never touched
    // here; opening the project reports a missing folder.
    const QStringList roots = trayRecentProjects(settings->value(settings_keys::kPinnedProjects).toStringList(),
                                                 settings->value(settings_keys::kRecentProjects).toStringList(),
                                                 kRecentLimit);
    for (const QString& root : roots) {
        const QString name = QFileInfo(root).fileName();
        QAction* action = menu->addAction(name.isEmpty() ? QDir::toNativeSeparators(root) : name, this, [this, root] {
            if (Entry* target = primary()) {
                restore(*target);
                if (target->hooks.openProject) {
                    target->hooks.openProject(root);
                }
            }
        });
        action->setToolTip(QDir::toNativeSeparators(root));
    }
    menu->menuAction()->setEnabled(!roots.isEmpty());
}

void TrayIcon::scheduleToolTip() {
    if (toolTipPending_ || icon_ == nullptr) {
        return;
    }
    toolTipPending_ = true;
    QMetaObject::invokeMethod(this, [this] { updateToolTip(); }, Qt::QueuedConnection);
}

void TrayIcon::updateToolTip() {
    toolTipPending_ = false;
    if (icon_ == nullptr) {
        return;
    }
    QStringList projects;
    int running = 0;
    for (const Entry& item : std::as_const(windows_)) {
        if (!item.window) {
            continue;
        }
        if (item.hooks.projectName) {
            projects.append(item.hooks.projectName());
        }
        if (item.hooks.run != nullptr) {
            running += static_cast<int>(item.hooks.run->runningTitles().size());
        }
        if (item.hooks.tests != nullptr) {
            running += static_cast<int>(item.hooks.tests->runningTitles().size());
        }
        if (item.hooks.debug != nullptr && item.hooks.debug->isActive()) {
            ++running;
        }
    }
    icon_->setToolTip(trayToolTip(projects, running));
}

void TrayIcon::post(SystemEvent event) {
    if (!notify_ || !QSystemTrayIcon::isSystemTrayAvailable() || !QSystemTrayIcon::supportsMessages()) {
        return;
    }
    // 背景工作不屬於哪個視窗：程式有任何視窗在前景就不通知 / A background task belongs to no window: no
    // notification while any window of the program is in front.
    const Entry* source = event.origin != 0 ? entry(event.origin) : primary();
    if (source == nullptr || (event.origin != 0 ? inFront(source->window) : QApplication::activeWindow() != nullptr)) {
        return;
    }
    event.origin = source->id;
    const qint64 wait = throttle_.add(event, clock_.elapsed());
    if (wait == 0) {
        flush();
    } else if (!flushTimer_->isActive()) {
        flushTimer_->start(static_cast<int>(wait));
    }
}

void TrayIcon::flush() {
    const qint64 now = clock_.elapsed();
    if (const qint64 wait = throttle_.remainingMs(now); wait > 0 && throttle_.hasPending()) {
        flushTimer_->start(static_cast<int>(wait));
        return;
    }
    const std::optional<SystemNotification> note = throttle_.take(now);
    if (!note) {
        return;
    }
    // 等待合併期間使用者已經回到視窗，就不必再通知 / The user came back to the window while it waited.
    const Entry* source = entry(note->origin);
    if ((source != nullptr && inFront(source->window)) || !ensureIcon()) {
        return;
    }
    if (!showIcon_) {
        // Windows 只有看得見的圖示能送通知：暫時顯示一下 / Windows sends notifications only from a visible icon, so
        // it shows for a while.
        transient_ = true;
        transientTimer_->start();
    }
    shown_ = *note;
    icon_->showMessage(note->title, note->message,
                       note->warning ? QSystemTrayIcon::Warning : QSystemTrayIcon::Information, kMessageMs);
}

void TrayIcon::onMessageClicked() {
    Entry* target = entry(shown_.origin);
    if (target == nullptr) {
        target = primary();
    }
    if (target == nullptr) {
        return;
    }
    restore(*target);
    QWidget* panel = nullptr;
    switch (shown_.kind) {
    case SystemEvent::Kind::RunFinished:
        panel = target->hooks.run;
        break;
    case SystemEvent::Kind::TestsFinished:
        panel = target->hooks.tests;
        break;
    case SystemEvent::Kind::DebuggerPaused:
        panel = target->hooks.debugPanel;
        break;
    case SystemEvent::Kind::AgentWaiting:
    case SystemEvent::Kind::AgentDone:
        if (target->hooks.showAgents) {
            target->hooks.showAgents();
        }
        break;
    case SystemEvent::Kind::TaskFinished:
    case SystemEvent::Kind::TaskCancelled:
        break;
    }
    if (panel != nullptr && target->hooks.showToolWindow) {
        target->hooks.showToolWindow(panel);
    }
}

void TrayIcon::restore(Entry& target) {
    QMainWindow* window = target.window;
    if (window == nullptr) {
        return;
    }
    target.hidden = false;
    window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
    window->show();
    window->raise();
    window->activateWindow();
}

void TrayIcon::restoreAll() {
    for (Entry& item : windows_) {
        if (item.window && (!item.window->isVisible() || item.window->isMinimized())) {
            restore(item);
        }
    }
    if (Entry* target = primary()) {
        restore(*target);
    }
}

void TrayIcon::showHiddenWindows() {
    for (Entry& item : windows_) {
        if (item.hidden) {
            restore(item);
        }
    }
}

void TrayIcon::toggleWindows() {
    const bool shown = std::any_of(windows_.cbegin(), windows_.cend(), [](const Entry& item) {
        return item.window && item.window->isVisible() && !item.window->isMinimized();
    });
    if (!shown) {
        restoreAll();
        return;
    }
    for (Entry& item : windows_) {
        if (item.window && item.window->isVisible()) {
            item.hidden = true;
            item.window->hide();
        }
    }
}

void TrayIcon::quit() {
    // 先讓開著的對話框決定能否離開 / Let an open modal dialog cancel the quit first.
    while (auto* dialog = QApplication::activeModalWidget()) {
        if (!dialog->close() || QApplication::activeModalWidget() == dialog) {
            return;
        }
    }
    showHiddenWindows();
    // Qt 可能先關浮動工具。讓主視窗先詢問存檔並記下版面，對話框期間視窗清單可能改變。
    // Qt may close floating tools first. Let their owners confirm and save the layout first.
    // A save prompt can change the window list.
    const auto windows = windows_;
    for (const Entry& item : windows) {
        if (item.window && item.window->isVisible() && !item.window->close()) {
            return;
        }
    }
    QApplication::closeAllWindows();
}

void TrayIcon::onTasksChanged() {
    const QList<SystemEvent> ended = tasks_.update(BackgroundTasks::instance().active(), clock_.elapsed());
    for (const SystemEvent& event : ended) {
        post(event);
    }
}

bool TrayIcon::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    if (type != QEvent::WindowActivate && type != QEvent::WindowStateChange && type != QEvent::WindowTitleChange) {
        return QObject::eventFilter(watched, event);
    }
    const auto found = std::find_if(windows_.cbegin(), windows_.cend(),
                                    [watched](const Entry& item) { return item.window.data() == watched; });
    if (found == windows_.cend()) {
        return QObject::eventFilter(watched, event);
    }
    if (type == QEvent::WindowActivate) {
        // 最近啟用的視窗排第一，系統匣的動作對它做 / The most recently activated window goes first; tray actions
        // apply to it.
        windows_.move(std::distance(windows_.cbegin(), found), 0);
    } else if (type == QEvent::WindowTitleChange) {
        scheduleToolTip();
    } else if (minimizeToTray_ && showIcon_ && icon_ != nullptr && found->window->isMinimized()) {
        // 在狀態變更事件裡直接藏起來會讓視窗系統錯亂，排到下一輪 / Hiding inside the state change confuses the
        // window system, so it waits a turn.
        QTimer::singleShot(0, this, [this, id = found->id] {
            Entry* target = entry(id);
            if (target != nullptr && target->window->isMinimized()) {
                target->hidden = true;
                target->window->hide();
            }
        });
    }
    return QObject::eventFilter(watched, event);
}

SystemSettingsPage::SystemSettingsPage(QWidget* parent)
    : SettingsPage(parent),
      showIcon_(new QCheckBox(tr("Show icon in the system tray"), this)),
      minimizeToTray_(new QCheckBox(tr("Minimize to tray"), this)),
      notify_(new QCheckBox(tr("Show system notifications when the window is not active"), this)) {
    const std::unique_ptr<QSettings> settings = openSettings();
    showIcon_->setChecked(settings->value(kShowIconKey, false).toBool());
    minimizeToTray_->setChecked(settings->value(kMinimizeToTrayKey, false).toBool());
    notify_->setChecked(settings->value(kNotificationsKey, true).toBool());
    auto* tray = new QGroupBox(tr("System Tray"), this);
    auto* trayLayout = new QVBoxLayout(tray);
    trayLayout->addWidget(showIcon_);
    // 從屬於上一個選項，縮排一格 / Subordinate to the option above, so indented one step.
    auto* indented = new QVBoxLayout;
    indented->setContentsMargins(uiUnit(), 0, 0, 0);
    indented->addWidget(minimizeToTray_);
    trayLayout->addLayout(indented);
    trayLayout->addWidget(notify_);
    minimizeToTray_->setEnabled(showIcon_->isChecked());
    connect(showIcon_, &QCheckBox::toggled, minimizeToTray_, &QWidget::setEnabled);
    const bool available = QSystemTrayIcon::isSystemTrayAvailable();
    if (!available) {
        showIcon_->setEnabled(false);
        minimizeToTray_->setEnabled(false);
        auto* note = new QLabel(tr("This desktop has no system tray."), tray);
        note->setWordWrap(true);
        trayLayout->addWidget(note);
    }
    notify_->setEnabled(available && QSystemTrayIcon::supportsMessages());
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tray);
    layout->addStretch(1);
}

QString SystemSettingsPage::title() const {
    return tr("System Settings");
}

void SystemSettingsPage::apply() {
    {
        const std::unique_ptr<QSettings> settings = openSettings();
        settings->setValue(kShowIconKey, showIcon_->isChecked());
        settings->setValue(kMinimizeToTrayKey, minimizeToTray_->isChecked());
        settings->setValue(kNotificationsKey, notify_->isChecked());
    }
    TrayIcon::applySettings();
}

}  // namespace je
