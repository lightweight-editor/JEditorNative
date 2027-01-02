#pragma once

#include <QSettings>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

namespace je {

/// 設定檔的鍵，集中在這裡避免各處各寫一份字串。
/// The settings keys, kept in one place so no module spells them on its own.
namespace settings_keys {
inline constexpr char kWindowGeometry[] = "window/geometry";
inline constexpr char kWindowState[] = "window/state";
inline constexpr char kDeferredDocks[] = "window/deferredDocks";
/// 離開時代理視窗是不是開著 / Whether the Agents window was open when the editor ended.
inline constexpr char kAgentsOpen[] = "window/agentsOpen";
/// 可以執行 agy usage 問 Antigravity 的額度 / May run agy usage to ask Antigravity for its limits.
inline constexpr char kAskAntigravity[] = "agents/askAntigravity";
/// 列在 Windows 的「開啟檔案」裡，預設開 / Listed under Windows' "Open with"; on by default.
inline constexpr char kOpenWith[] = "windows/openWith";
inline constexpr char kLastProject[] = "project/last";
inline constexpr char kOpenFiles[] = "project/openFiles";
inline constexpr char kRecentFiles[] = "project/recentFiles";
inline constexpr char kServerPrefix[] = "lsp/";
inline constexpr char kInterpreter[] = "run/interpreter";
inline constexpr char kRecentProjects[] = "project/recentProjects";
inline constexpr char kOpenProjectMode[] = "project/openMode";
inline constexpr char kKeymapPrefix[] = "keymap/";
// 以下放在每個專案自己的群組裡（見 projectGroup）
// The keys below live in each project's own group (see projectGroup).
inline constexpr char kProjectRoot[] = "root";
inline constexpr char kProjectOpenFiles[] = "openFiles";
inline constexpr char kProjectCurrentFile[] = "currentFile";
inline constexpr char kProjectExcluded[] = "excluded";
inline constexpr char kProjectFolders[] = "folders";
/// 不要再建議排除裝了很多檔案的資料夾 / Do not suggest excluding crowded folders any more.
inline constexpr char kKeepsCrowded[] = "keepsCrowdedFolders";
inline constexpr char kProjectInterpreter[] = "interpreter";
inline constexpr char kRemoteHosts[] = "remoteHosts";
// 和主要語言伺服器並行的檢查伺服器指令；空白用預設，"none" 停用（目前只有 Python 的 ruff server）
// The linting server run beside a language's primary server; empty uses the default, "none" turns it
// off (only ruff server for Python so far).
inline constexpr char kLinterPrefix[] = "linter/";
inline constexpr char kLinterDisabled[] = "none";
/// 每個專案的中斷點，放在 projectKey() 底下 / Each project's breakpoints, under projectKey().
inline constexpr char kBreakpoints[] = "breakpoints";
inline constexpr char kFileInspections[] = "inspectionRules";
inline constexpr char kDatabaseSources[] = "database/sources";
inline constexpr char kTerminalShell[] = "terminal/shell";
// 外觀 / Appearance
inline constexpr char kAppearanceTheme[] = "appearance/theme";
inline constexpr char kAppearanceScheme[] = "appearance/colorScheme";
inline constexpr char kAppearanceStyle[] = "appearance/style";
inline constexpr char kUiScale[] = "appearance/uiScale";
inline constexpr char kMenuBarRow[] = "appearance/menuBarRow";
inline constexpr char kUiFontFamily[] = "appearance/uiFontFamily";
inline constexpr char kUiFontSize[] = "appearance/uiFontSize";
inline constexpr char kEditorFontFamily[] = "editor/fontFamily";
inline constexpr char kEditorFontSize[] = "editor/fontSize";
// 編輯器（Settings › Editor）；預設值照 PyCharm / The editor (Settings › Editor), with PyCharm's defaults.
inline constexpr char kEditorRightMargin[] = "editor/rightMargin";
inline constexpr char kEditorVisualGuides[] = "editor/visualGuides";
inline constexpr char kEditorShowWhitespace[] = "editor/showWhitespace";
inline constexpr char kEditorIndentGuides[] = "editor/indentGuides";
inline constexpr char kEditorBreadcrumbs[] = "editor/breadcrumbs";
inline constexpr char kEditorStickyLines[] = "editor/stickyLines";
inline constexpr char kEditorInlayHints[] = "editor/inlayHints";
inline constexpr char kEditorSoftWrapFiles[] = "editor/softWrapFiles";
inline constexpr char kEditorStripTrailingSpaces[] = "editor/stripTrailingSpaces";
inline constexpr char kEditorEnsureFinalNewline[] = "editor/ensureFinalNewline";
/// 明確存檔（Ctrl+S、Save All）前先排版 / Reformat before an explicit save (Ctrl+S, Save All).
inline constexpr char kEditorReformatOnSave[] = "editor/reformatOnSave";
inline constexpr char kEditorIndentPrefix[] = "editor/indent/";
inline constexpr char kPythonFileTemplate[] = "editor/template/python";
inline constexpr char kProjectsDirectory[] = "project/projectsDirectory";
inline constexpr char kPinnedProjects[] = "project/pinnedProjects";
// Python 整合工具 / Python Integrated Tools
inline constexpr char kDefaultTestRunner[] = "python/testRunner";
inline constexpr char kDocstringFormat[] = "python/docstringFormat";
// 版本控制 / Version Control
inline constexpr char kGitExecutable[] = "vcs/gitExecutable";
/// JavaScript 除錯用的 Node.js；空白時找 PATH / The Node.js for JavaScript debugging; empty means PATH.
inline constexpr char kNodeExecutable[] = "debug/nodeExecutable";
/// 只停在自己的程式碼，不進入函式庫 / Stop only in the user's own code, never in libraries.
inline constexpr char kDebugJustMyCode[] = "debug/justMyCode";
inline constexpr char kDebugChildProcesses[] = "debug/childProcesses";
inline constexpr char kGitUpdateMethod[] = "vcs/updateMethod";
/// 審查時，自己改的算看過 / In a review, the user's own changes count as seen.
inline constexpr char kReviewCountOwn[] = "review/countOwn";
/// 審查時，只改空白的算看過 / In a review, changes to whitespace alone count as seen.
inline constexpr char kReviewIgnoreSpace[] = "review/ignoreSpace";
inline constexpr char kCommitMessageMargin[] = "vcs/commitMessageMargin";
}  // namespace settings_keys

/// 編輯器設定的預設值（照 PyCharm）/ Editor setting defaults, as in PyCharm.
namespace settings_defaults {
inline constexpr int kRightMargin = 120;
inline constexpr char kVisualGuides[] = "";
inline constexpr bool kShowWhitespace = false;
inline constexpr bool kIndentGuides = true;
inline constexpr bool kBreadcrumbs = true;
inline constexpr bool kStickyLines = true;
inline constexpr bool kInlayHints = true;
inline constexpr char kSoftWrapFiles[] = "*.md; *.txt; *.rst; *.adoc";
inline constexpr char kStripTrailingSpaces[] = "modified";
inline constexpr bool kEnsureFinalNewline = true;
inline constexpr bool kReformatOnSave = false;
inline constexpr int kIndentSize = 4;
inline constexpr char kTestRunner[] = "autodetect";
inline constexpr char kDocstringFormat[] = "rest";
inline constexpr char kUpdateMethod[] = "ff-only";
inline constexpr int kCommitMessageMargin = 72;
}  // namespace settings_defaults

/// 開啟專案的方式：每次詢問、一律在新視窗、一律在目前視窗。
/// How a project opens: ask each time, always in a new window, always in this window.
inline constexpr char kOpenModeAsk[] = "ask";
inline constexpr char kOpenModeNewWindow[] = "new";
inline constexpr char kOpenModeThisWindow[] = "this";

/// 某語言預設的縮排寬度（PyCharm：JSON 與 YAML 兩格，其餘四格）/ A language's default indent (PyCharm: 2 for JSON and YAML, else 4).
int defaultIndentSize(const QString& languageId);
/// 某語言的縮排寬度：設定 editor/indent/<語言>，沒有時用預設 / A language's indent: editor/indent/<language>, else the default.
int indentSize(const QString& languageId);

/// git 程式：設定裡指定的，沒有時用 PATH 上的 git / The git program: the configured one, else git on PATH.
QString gitExecutable();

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

/// 某專案在設定檔裡的群組名稱（由路徑雜湊而來，INI 的鍵不能含路徑分隔字元）。
/// The settings group of a project, a hash of its path, since INI keys cannot hold path separators.
QString projectGroup(const QString& root);

/// 由選單文字得到動作的設定名稱，例如 "Go to File…" → "GoToFile"；用在 keymap/<名稱>。
/// The settings name of an action from its menu text, e.g. "Go to File…" → "GoToFile"; used as
/// keymap/<name>.
QString actionSettingsName(const QString& menuText);

/// 設定檔所在的資料夾（使用者配色、外掛等放在它底下）/ The folder holding the settings file, where user schemes and plugins live.
QString configDirectory();

/// 介面縮放設定："auto"（或空白）表示依螢幕 DPI，否則是 0.5–3 的倍數，例如 "1.25" 或 "125%"。
/// The UI scale setting: "auto" (or empty) follows the screen's DPI; otherwise a factor from 0.5 to 3,
/// such as "1.25" or "125%". Returns nothing for auto or an invalid value.
std::optional<double> parseUiScale(const QString& text);

}  // namespace je
