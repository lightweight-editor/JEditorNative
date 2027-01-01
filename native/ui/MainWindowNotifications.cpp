// MainWindow 的 Notifications：每個視窗一個通知中心，狀態列最右邊的鈴鐺開關 Notifications 工具視窗，工具視窗
// 第一次使用才建立。
// MainWindow's Notifications: one notification centre per window, the bell at the right end of the status bar
// toggles the Notifications tool window, and the tool window is created on first use.

#include "ui/MainWindow.h"

#include "core/LspManager.h"
#include "ui/NotificationCenter.h"
#include "ui/NotificationsPanel.h"
#include "ui/RecoveryController.h"
#include "ui/ToolWindows.h"
#include "ui/UpdateChecker.h"

#include <QAction>
#include <QMenu>
#include <QStatusBar>

namespace je {

void MainWindow::createNotifications() {
    // 在其他元件之前建立，啟動途中的通知也收得到 / Created before the other parts, so start-up notifications arrive.
    new NotificationCenter(this);
    connect(lsp_, &LspManager::notification, this, [this](const Notification& message) { NotificationCenter::post(this, message); });
}

void MainWindow::createRecovery() {
    recovery_ = new RecoveryController(this, [this](const QString& path) { return openFile(path); });
    updates_ = new UpdateChecker(QStringLiteral(JEDITOR_VERSION), this);
}

// PyCharm 的 Notifications 工具視窗預設沒有快捷鍵 / PyCharm's Notifications tool window has no default shortcut.
void MainWindow::addNotificationActions(QMenu* view) {
    QAction* action = addAction(view, tr("Notifications"), QKeySequence(), [this] { toggleNotifications(); });
    action->setObjectName(QStringLiteral("showNotifications"));
    toolWindows_->link(QStringLiteral("notifications"), action);
}

void MainWindow::addNotificationBell() {
    auto* bell = new NotificationBell(NotificationCenter::of(this), this);
    connect(bell, &QToolButton::clicked, this, &MainWindow::toggleNotifications);
    statusBar()->addPermanentWidget(bell);
}

void MainWindow::toggleNotifications() {
    auto* panel = findChild<NotificationsPanel*>();
    if (panel == nullptr) {
        panel = new NotificationsPanel(NotificationCenter::of(this), this);
        toolWindows_->addPanel(QStringLiteral("notifications"), panel, tr("Notifications"));
    } else if (toolWindows_->isShowing(panel)) {
        toolWindows_->conceal(panel);
        return;
    }
    showToolPanel(panel);
}

}  // namespace je
