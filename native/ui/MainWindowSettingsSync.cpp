// MainWindow 的自動設定同步：開著「自動同步設定」時，啟動後不久與之後每十分鐘，透過 Settings Repository 的 Git 倉庫同步。
// The automatic settings sync part of MainWindow: with Sync Settings Automatically on, settings sync through the
// Settings Repository's Git repository shortly after start and every ten minutes after that.

#include "ui/MainWindow.h"

#include "ui/NotificationCenter.h"
#include "ui/SettingsTransferDialog.h"

#include <QAction>
#include <QMenu>
#include <QStatusBar>
#include <QTimer>

namespace je {

namespace {

constexpr int kStatusMs = 8000;
constexpr int kFirstSyncMs = 5000;
constexpr int kSyncIntervalMs = 10 * 60 * 1000;

}  // namespace

void MainWindow::addSettingsSync(QMenu* manage, std::function<void()> reapply) {
    QAction* automatic = addAction(manage, tr("Sync Settings Automatically"), QKeySequence(), [] {});
    automatic->setCheckable(true);
    automatic->setChecked(SettingsTransferDialog::automaticSync());
    auto* timer = new QTimer(this);
    timer->setInterval(kSyncIntervalMs);
    const auto sync = [this, reapply] {
        if (SettingsTransferDialog::automaticSync()) {
            // 自動同步的結果（包括兩邊都改過的衝突）進通知，可在設定裡改成不跳出
            // Automatic sync results, conflicts included, become notifications; Settings can turn their popup off.
            const auto report = [this](const QString& text) {
                if (!NotificationCenter::post(this, {.group = QStringLiteral("Settings Sync"), .title = tr("Settings Sync"), .content = text})) {
                    statusBar()->showMessage(text, kStatusMs);
                }
            };
            SettingsTransferDialog::syncAutomatically(this, report, reapply);
        }
    };
    connect(timer, &QTimer::timeout, this, sync);
    connect(automatic, &QAction::toggled, this, [this, timer, sync](bool enabled) {
        SettingsTransferDialog::setAutomaticSync(enabled);
        if (!enabled) {
            timer->stop();
            return;
        }
        // 還沒選倉庫時先選 / Choose a repository first when none is set.
        if (SettingsTransferDialog::repository().isEmpty()) {
            SettingsTransferDialog::chooseRepository(this);
        }
        timer->start();
        sync();
    });
    if (automatic->isChecked()) {
        timer->start();
        QTimer::singleShot(kFirstSyncMs, this, sync);
    }
}

}  // namespace je
