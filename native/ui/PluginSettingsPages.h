#pragma once

#include "ui/SettingsPage.h"

#include <QHash>

class QCheckBox;
class QFormLayout;
class QGroupBox;
class QTableWidget;
class QTreeWidget;

namespace je {

/// 設定裡的「外掛」頁：列出內建與使用者外掛，可停用、安裝與打開外掛資料夾。
/// The Plugins page of the settings: lists built-in and user plugins, which can be disabled,
/// installed, or opened in their folder.
class PluginsSettingsPage : public SettingsPage {
    Q_OBJECT

public:
    explicit PluginsSettingsPage(QWidget* parent = nullptr);

    QString title() const override;
    /// 寫入停用清單並重新載入外掛與語言表；已開的分頁重開後套用。
    /// Write the disabled list and reload plugins and languages; open tabs pick it up when reopened.
    void apply() override;

    /// 重新載入外掛、語言與上色規則（安裝或停用之後）/ Reload plugins, languages and rules after a change.
    static void reloadPlugins();

    /// 每個語言的排版程式選擇：format/<語言>，值為空（自動）、server、ruff 或 plugin:<外掛>。
    /// Each language's formatter choice: format/<language>, empty (automatic), server, ruff or plugin:<id>.
    static constexpr char kFormatterPrefix[] = "format/";

private:
    QWidget* createInstalledTab();
    void populate();
    void installFromFolder();
    void showPluginSettings();

    QTreeWidget* list_;
    QGroupBox* settingsBox_ = nullptr;
    QFormLayout* settingsForm_ = nullptr;
    /// 還沒套用的外掛設定：外掛 → 鍵 → 值 / Plugin settings not yet applied: plugin → key → value.
    QHash<QString, QHash<QString, QString>> pendingSettings_;
};

/// 設定裡的「語言」頁：每個語言的副檔名、來源外掛與語言伺服器指令（lsp/<id>）。
/// The Languages page of the settings: each language's extensions, its plugin and its language
/// server command (the lsp/<id> setting).
class LanguagesSettingsPage : public SettingsPage {
    Q_OBJECT

public:
    explicit LanguagesSettingsPage(QWidget* parent = nullptr);

    QString title() const override;
    void apply() override;

private:
    void populate();

    QTableWidget* table_;
    QCheckBox* ruffLinter_;
};

}  // namespace je
