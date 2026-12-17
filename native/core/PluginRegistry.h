#pragma once

#include "core/PluginCommands.h"

#include <QByteArray>
#include <QJsonArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// 外掛提供的一個檔案：翻譯表、配色或主題。file 是絕對路徑（內建外掛是 ":/plugins/..." 資源路徑）。
/// One file a plugin contributes: a translation table, a colour scheme or a theme. file is an
/// absolute path (a ":/plugins/..." resource path for built-in plugins).
struct PluginContribution {
    QString name;
    QString file;
    /// 只有翻譯有語系，例如 "zh_TW" / Only translations have a locale, e.g. "zh_TW".
    QString locale;
    /// 只有即時範本有語言（空白表示所有語言）/ Only live templates have a language (empty for all).
    QString language;
};

/// 一個外掛的說明檔（plugin.json）讀到的內容；其餘檔案要用到時才讀。
/// What a plugin's manifest (plugin.json) says; every other file is read only when needed.
struct PluginInfo {
    QString id;
    QString name;
    QString version;
    QString description;
    /// 外掛資料夾（內建外掛是資源路徑）/ The plugin's folder (a resource path for built-ins).
    QString directory;
    bool builtIn = false;
    bool enabled = true;
    QJsonArray languages;
    QList<PluginContribution> translations;
    QList<PluginContribution> colorSchemes;
    QList<PluginContribution> themes;
    QList<PluginContribution> snippets;
    // 第 2 版格式：外部指令、排版程式、新檔範本與外掛自己的設定（docs/plugins.md）
    // Format version 2: external commands, formatters, file templates and the plugin's own settings.
    int formatVersion = 1;
    QList<PluginCommand> commands;
    QList<PluginFormatter> formatters;
    QList<PluginFileTemplate> fileTemplates;
    QList<PluginSetting> settings;
    QList<PluginLanguageServer> primaryLanguageServers;
    QList<PluginLanguageServer> languageServers;
    /// 被略過的項目與原因；外掛其餘部分照常載入 / Skipped entries and why; the rest of the plugin still loads.
    QStringList warnings;
};

/// 解析 plugin.json；格式不對時回傳空值並寫入 error。
/// Parse a plugin.json; nothing, with error set, when it is malformed.
std::optional<PluginInfo> parsePluginManifest(const QByteArray& json, const QString& directory, bool builtIn,
                                              QString* error);

/// 掃描內建與使用者的外掛。只讀說明檔，所以啟動時幾乎不花時間與記憶體。
/// Scans the built-in and the user's plugins. Only manifests are read, so start-up costs next to
/// nothing in time or memory.
class PluginRegistry {
public:
    /// 整個程式共用的登錄表，第一次用到時掃描 / The registry shared by the program, scanned on first use.
    static PluginRegistry& instance();

    /// 從這些資料夾掃描（後面的同 id 外掛取代前面的，讓使用者外掛能覆寫內建的）。
    /// Scan these folders; a later plugin with the same id replaces an earlier one, so a user plugin
    /// can override a built-in.
    void scan(const QStringList& builtInRoots, const QStringList& userRoots, const QStringList& disabledIds);

    /// 用預設位置重新掃描（設定改了之後）/ Rescan the default locations, after the settings changed.
    void reload();

    const QList<PluginInfo>& plugins() const { return plugins_; }
    const QStringList& errors() const { return errors_; }

    QList<PluginContribution> translations() const;
    QList<PluginContribution> colorSchemes() const;
    QList<PluginContribution> themes() const;
    QList<PluginContribution> snippets() const;
    QList<PluginCommand> commands() const;
    QList<PluginFormatter> formatters() const;
    QList<PluginFileTemplate> fileTemplates() const;
    QList<PluginLanguageServer> primaryLanguageServers() const;
    QList<PluginLanguageServer> languageServers() const;
    /// 依 id 找外掛（只找啟用的）/ The enabled plugin with this id, if any.
    const PluginInfo* plugin(const QString& id) const;

    /// 外掛設定的值：使用者填的，沒填就是說明檔的預設值 / A plugin setting: the user's value, else the manifest default.
    static QString settingValue(const PluginInfo& plugin, const QString& key);
    static void setSettingValue(const QString& pluginId, const QString& key, const QString& value);

    /// 使用者外掛所在的資料夾：設定檔旁邊的 plugins / The user plugin folder: "plugins" next to the settings file.
    static QString userPluginDirectory();
    /// 內建外掛的資源根目錄 / The resource root of the built-in plugins.
    static QString builtInPluginRoot();

    static QStringList disabledIds();
    static void setDisabledIds(const QStringList& ids);

private:
    void scanRoot(const QString& root, bool builtIn, const QStringList& disabledIds, qint64& remaining);

    QList<PluginInfo> plugins_;
    QStringList errors_;
};

}  // namespace je
