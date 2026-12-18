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

    /// 匯出所選類別到使用者挑選的檔案 / Export the chosen categories to a file the user picks.
    static void exportSettings(QWidget* parent);
    /// 匯入後呼叫 applied，讓主視窗重新套用主題、快捷鍵與範本 / applied lets the window reapply theme, keymap and templates.
    static void importSettings(QWidget* parent, std::function<void()> applied);
    /// Settings Repository：選擇自己複製的 Git 倉庫，再推送或拉取設定 / Choose a cloned Git repository, then push or pull settings.
    static void chooseRepository(QWidget* parent);
    static void pushRepository(QWidget* parent);
    static void pullRepository(QWidget* parent, std::function<void()> applied);
    /// 自動同步：不問問題，結果用 report 回報（狀態列）/ Automatic sync: asks nothing and reports through report
    /// (the status bar).
    static void syncAutomatically(QWidget* parent, std::function<void(const QString&)> report, std::function<void()> applied);
    static bool automaticSync();
    static QString repository();
    static void setAutomaticSync(bool enabled);

private:
    QListWidget* list_;
    QList<SettingsCategory> available_;
};

}  // namespace je
