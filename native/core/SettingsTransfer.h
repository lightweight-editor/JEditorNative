#pragma once

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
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

/// 值是編輯器之後會執行的程式或指令列的設定鍵：語言伺服器（lsp/ 開頭）、檢查伺服器（linter/ 開頭）、
/// git 執行檔（vcs/gitExecutable）與終端機 shell（terminal/shell）。匯入或同步要新增或改變它們時先問使用者，
/// 免得被竄改的匯出檔或共用設定倉庫讓編輯器執行任意程式。白名單加了新的程式鍵時，也要加進這裡。
/// The keys whose value is a program or command line the editor runs later: language servers (prefix lsp/),
/// linting servers (prefix linter/), the git executable (vcs/gitExecutable) and the terminal shell
/// (terminal/shell). An import or sync asks the user before adding or changing them, so a tampered export or
/// shared settings repository cannot make the editor run an arbitrary program. A program key added to the
/// allowlist must be added here too.
bool isExecutableSettingKey(const QString& key);

/// 匯入會新增或改變的一個程式設定；current 為空表示目前沒有設定 / One program setting an import would add or
/// change; an empty current means it is not set now.
struct ExecutableSettingChange {
    QString key;
    QString current;
    QString incoming;
};

/// 套用所選類別時會新增或改變的程式設定，還不寫入任何東西。值不變、移除或改成空白（回到內建預設）的不算。
/// The program settings that applying the chosen categories would add or change, without writing anything. Keys
/// that stay the same, are removed or become empty (back to the built-in default) are not listed.
QList<ExecutableSettingChange> executableSettingChanges(const SettingsBundle& bundle, const QList<SettingsCategory>& chosen,
                                                        const QSettings& settings);
/// kept 裡的鍵保留目前的值（使用者拒絕的程式設定），其餘照匯入取代 / Keys in kept keep their current value (the
/// program settings the user declined); everything else is replaced from the import.
void applySettingsValues(const SettingsBundle& bundle, const QList<SettingsCategory>& chosen, QSettings& settings,
                         const QStringList& kept = {});

}  // namespace je
