#pragma once

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>
#include <QVariantMap>

#include <optional>

class QSettings;

namespace je {

/// 匯出檔與其中每個使用者檔案的大小上限 / The size limits of an export and of each user file in it.
inline constexpr qsizetype kMaxSettingsExport = 8 * 1024 * 1024;
inline constexpr qsizetype kMaxSettingsFile = 1024 * 1024;
inline constexpr int kMaxSettingsFiles = 256;

/// 可匯出的設定類別（PyCharm 的 Export Settings 元件）。視窗版面、專案、資料庫連線、直譯器與提交記錄
/// 只屬於這台電腦或某個專案，永遠不匯出也不匯入。
/// The categories that can be exported (PyCharm's Export Settings components). Window layout,
/// projects, database connections, interpreters and commit history belong to one machine or project
/// and are never exported or imported.
enum class SettingsCategory { Appearance, Editor, Keymap, Languages, Tools, Plugins, LiveTemplates, ColorSchemes };

QList<SettingsCategory> allSettingsCategories();
/// 白名單裡設定鍵的類別；不在名單上的鍵沒有類別 / A key's category from the allowlist; other keys have none.
std::optional<SettingsCategory> settingsCategoryOf(const QString& key);
/// 設定資料夾裡可匯出的檔案（相對路徑）的類別 / The category of an exportable file, relative to the settings folder.
std::optional<SettingsCategory> settingsFileCategory(const QString& relativePath);

struct SettingsBundle {
    QList<SettingsCategory> categories;
    QVariantMap values;
    QMap<QString, QByteArray> files;
};

/// 讀出所選類別的設定值；只碰記憶體中的 QSettings，可在 GUI 執行緒呼叫。
/// Read the chosen categories' values. It touches only the in-memory QSettings, so the GUI thread may call it.
SettingsBundle collectSettings(const QSettings& settings, const QList<SettingsCategory>& categories);
/// 在工作執行緒讀入所選類別的使用者檔案；超過上限時回傳 false。
/// On a worker, read the chosen categories' user files. Returns false when a limit is exceeded.
bool collectSettingsFiles(SettingsBundle& bundle, const QString& configDirectory);

QByteArray encodeSettings(const SettingsBundle& bundle);
/// 驗證格式、白名單與大小；任何一項不符就整份拒絕 / Validate the format, allowlist and sizes, rejecting the whole file on any failure.
std::optional<SettingsBundle> decodeSettings(const QByteArray& data);

/// 在工作執行緒以 QSaveFile 寫入所選類別的檔案 / On a worker, write the chosen categories' files through QSaveFile.
bool writeSettingsFiles(const SettingsBundle& bundle, const QList<SettingsCategory>& chosen, const QString& configDirectory);
void applySettingsValues(const SettingsBundle& bundle, const QList<SettingsCategory>& chosen, QSettings& settings);

}  // namespace je
