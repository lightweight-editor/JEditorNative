#pragma once

#include <QByteArray>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

namespace je {

/// python.org 的 Windows 安裝程式：完整版號、網址、SHA-256 與大小，釘在程式裡，下載後一律比對。
/// A python.org Windows installer: full version, URL, SHA-256 and size, pinned in the program and
/// always checked after the download.
struct PythonRelease {
    QString version;
    int minor = 0;
    QString url;
    QString sha256;
    qint64 size = 0;
};

/// 3.10–3.14 各自最後一個有 Windows 安裝程式的版本 / The last release of 3.10–3.14 that has a Windows installer.
const QList<PythonRelease>& pinnedPythonReleases();
const PythonRelease* pinnedRelease(int minor);

/// 可以選的 Python 版本；version 是要交給安裝工具的版本字串（例如 "3.14" 或 "3.14.11"）。
/// A Python version that can be chosen; version is what the installing tool is given ("3.14" or "3.14.11").
struct OfferedPython {
    QString version;
    int minor = 0;
    bool recommended = false;
    friend bool operator==(const OfferedPython&, const OfferedPython&) = default;
};

/// 沒有 uv 時的預設清單：釘住的版本，最新的穩定版標為推薦。
/// The list without uv: the pinned versions, the newest stable one marked recommended.
QList<OfferedPython> defaultOfferedPythons();

/// 解析 `uv python list --only-downloads --output-format json`：只取 CPython 一般版（不含 free-threaded、
/// alpha、beta、rc），每個次版本取最新的修補版，限 3.10 以上；最新的次版本標為推薦。
/// Parse `uv python list --only-downloads --output-format json`: standard CPython builds only (no
/// free-threaded, alpha, beta or rc), the newest patch per minor, 3.10 and later; the newest minor is
/// recommended.
QList<OfferedPython> parseUvDownloads(const QByteArray& json);

/// 已安裝的直譯器 / An installed interpreter.
struct InstalledPython {
    QString version;
    QString path;
};

/// 解析 `uv python list --only-installed --output-format json`，取有路徑的 CPython。
/// Parse `uv python list --only-installed --output-format json`, keeping CPython entries with a path.
QList<InstalledPython> parseUvInstalled(const QByteArray& json);

/// 安裝方式，依偏好排序 / Installation strategies, in order of preference.
enum class InstallStrategy { Uv, Winget, PythonOrg };

/// 找得到的安裝工具（空字串表示沒有）/ The installing tools that were found (empty when missing).
struct InstallTools {
    QString uv;
    QString winget;
    QString curl;
};

/// 某個次版本可用的安裝方式：uv、winget、python.org（只有釘住了 SHA-256 的版本才行）。
/// The strategies available for a minor version: uv, winget, python.org (only for pinned versions).
QList<InstallStrategy> availableStrategies(const InstallTools& tools, int minor);

QString strategyName(InstallStrategy strategy);

/// 每種方式的指令（參數清單，第一個是程式）/ The commands of each strategy (argument lists, program first).
QStringList uvInstallCommand(const QString& uv, const QString& version);
QStringList uvInstalledListCommand(const QString& uv);
QStringList wingetInstallCommand(const QString& winget, int minor);
QStringList curlDownloadCommand(const QString& curl, const PythonRelease& release, const QString& target);
QStringList pythonOrgInstallCommand(const QString& installer);

/// 檔案的 SHA-256（小寫十六進位），讀不到時回傳空字串 / A file's SHA-256 in lower-case hex; empty when unreadable.
QString fileSha256(const QString& path);

/// 下載的安裝程式是否和釘住的 SHA-256 與大小相符 / Whether a downloaded installer matches the pinned digest and size.
bool verifyDownload(const QString& path, const PythonRelease& release, QString* error);

/// 可能放 uv 的地方：PATH、專案虛擬環境、uv 與 cargo 的預設安裝位置（存在與否都列）。
/// Where uv may be: PATH, the project's virtual environment, the default uv and cargo install folders
/// (listed whether or not they exist).
QStringList uvCandidates(const QProcessEnvironment& environment, const QString& projectRoot);

/// python.org 安裝程式裝在使用者資料夾的直譯器：<programs>/Python3XX/python.exe（傳入 %LOCALAPPDATA%\Programs\Python）。
/// Interpreters installed per user by the python.org installer: <programs>/Python3XX/python.exe, given
/// %LOCALAPPDATA%\Programs\Python.
QStringList pythonOrgInstalls(const QString& programsPythonDir);

/// 從路徑或 `python --version` 的輸出取出 "3.12" 這樣的次版本，取不到時回傳 0。
/// The minor version ("3.12" → 12) from `python --version` output; 0 when there is none.
int pythonMinorFromVersionText(const QString& text);

}  // namespace je
