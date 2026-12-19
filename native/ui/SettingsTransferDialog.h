#pragma once

#include "core/SettingsTransfer.h"

#include <QDialog>

#include <functional>

class QListWidget;

namespace je {

/// File › Manage IDE Settings：選擇要匯出或匯入的設定類別。檔案讀寫都在工作執行緒。
/// File › Manage IDE Settings: choose which setting categories to export or import. File I/O runs on a worker.
class SettingsTransferDialog final : public QDialog {
    Q_OBJECT

public:
    SettingsTransferDialog(const QString& title, const QString& note, const QList<SettingsCategory>& available,
                           QWidget* parent = nullptr);
    QList<SettingsCategory> chosen() const;

    static QString categoryTitle(SettingsCategory category);
    /// 匯入或同步會新增或改變要執行的程式時請使用者確認（預設保留目前的值）；回傳要保留目前值的鍵，
    /// 沒有變更或使用者同意時為空。
    /// Ask the user before an import or sync adds or changes a program the editor runs (keeping the current
    /// values is the default). Returns the keys to keep as they are: empty when nothing changes or the user approves.
    static QStringList confirmPrograms(QWidget* parent, const QList<ExecutableSettingChange>& changes);

    /// 匯出所選類別到使用者挑選的檔案 / Export the chosen categories to a file the user picks.
    static void exportSettings(QWidget* parent);
    /// 匯入後呼叫 applied，讓主視窗重新套用主題、快捷鍵與範本 / applied lets the window reapply theme, keymap and templates.
    static void importSettings(QWidget* parent, std::function<void()> applied);
    /// Settings Repository：選擇自己複製的 Git 倉庫，再推送或拉取設定 / Choose a cloned Git repository, then push or pull settings.
    static void chooseRepository(QWidget* parent);
    static void pushRepository(QWidget* parent);
    static void pullRepository(QWidget* parent, std::function<void()> applied);
    /// 自動同步：結果用 report 回報（狀態列）；只有倉庫帶來新的程式設定時才詢問，而且等使用者回到這個程式才問。
    /// Automatic sync: reports through report (the status bar). It asks only when the repository brings new program
    /// settings, and only once the user is back in the application.
    static void syncAutomatically(QWidget* parent, std::function<void(const QString&)> report, std::function<void()> applied);
    static bool automaticSync();
    static QString repository();
    static void setAutomaticSync(bool enabled);

private:
    QListWidget* list_;
    QList<SettingsCategory> available_;
};

}  // namespace je
