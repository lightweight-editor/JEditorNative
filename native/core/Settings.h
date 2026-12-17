#pragma once

#include <QSettings>
#include <QString>
#include <QStringList>

#include <memory>

namespace je {

/// 設定檔的鍵，集中在這裡避免各處各寫一份字串。
/// The settings keys, kept in one place so no module spells them on its own.
namespace settings_keys {
inline constexpr char kWindowGeometry[] = "window/geometry";
inline constexpr char kWindowState[] = "window/state";
inline constexpr char kLastProject[] = "project/last";
inline constexpr char kOpenFiles[] = "project/openFiles";
inline constexpr char kRecentFiles[] = "project/recentFiles";
inline constexpr char kServerPrefix[] = "lsp/";
inline constexpr char kInterpreter[] = "run/interpreter";
/// 每個專案的中斷點，放在 projectKey() 底下 / Each project's breakpoints, under projectKey().
inline constexpr char kBreakpoints[] = "breakpoints";
}  // namespace settings_keys

/// 開啟使用者設定（INI，放在使用者的設定資料夾）。
/// Open the user settings (INI, in the user's configuration folder).
std::unique_ptr<QSettings> openSettings();

/// 使用者為某語言指定的伺服器指令，沒有指定時回傳空清單。
/// The server command the user set for a language, or an empty list when there is none.
QStringList serverOverride(const QSettings& settings, const QString& languageId);

/// 某專案專屬設定的完整鍵："projects/<根目錄雜湊>/name"；路徑不直接當鍵，因為 INI 鍵不能含斜線。
/// The full key of a project-specific setting, "projects/<root hash>/name"; the path itself cannot
/// be the key because INI keys cannot hold slashes.
QString projectKey(const QString& projectRoot, const QString& name);

/// 把路徑加到最近開啟清單的最前面，去掉重複，最多保留 limit 個。
/// Put a path at the front of a recent list, without duplicates, keeping at most limit entries.
QStringList pushRecent(QStringList recent, const QString& path, int limit);

}  // namespace je
