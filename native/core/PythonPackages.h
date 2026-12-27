#pragma once

#include "core/Packages.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// PyPI JSON API（https://pypi.org/pypi/<名稱>/json）中 Python Packages 工具視窗用得到的部分。
/// The part of the PyPI JSON API (https://pypi.org/pypi/<name>/json) the Python Packages tool window uses.
struct PyPiProject {
    QString name;
    QString summary;
    /// PyPI 認定的最新版（通常是最新的正式版）/ PyPI's current version, normally the newest final release.
    QString latest;
    QString homePage;
    QString documentation;
    QString source;
    QString requiresPython;
    /// 由新到舊，不含全部檔案都被撤回（yanked）的版本 / Newest first, without releases whose files were all yanked.
    QStringList versions;
};

/// 解析 PyPI 的專案 JSON；不是專案 JSON 時傳回空值 / Parse PyPI's project JSON; empty when it is not one.
std::optional<PyPiProject> parsePyPiProject(const QByteArray& json);

/// PEP 503 的正規化名稱（小寫，連續的 - _ . 換成一個 -）/ The PEP 503 normalised name.
QString normalizedPackageName(const QString& name);
/// 是否是合法的套件名稱（PEP 508），才能安全放進網址與指令 / Whether this is a valid PEP 508 project name,
/// so it is safe in a URL and a command.
bool isValidPackageName(const QString& name);

/// 依 PEP 440 比較兩個版本（epoch、發行段、a/b/rc、post、dev、local）；無法解析的版本排在所有合法版本之前。
/// Compare two versions by PEP 440 (epoch, release, a/b/rc, post, dev, local); an unparsable version sorts
/// before every valid one. Negative, zero or positive like strcmp.
int comparePythonVersions(const QString& left, const QString& right);
/// 是否為預覽版（a、b、rc 或 dev）/ Whether this is a pre-release (a, b, rc or dev).
bool isPreReleaseVersion(const QString& version);
/// 由新到舊排序 / Sort newest first.
void sortVersionsDescending(QStringList& versions);
enum class PackageUpdate { Unknown, Current, Available };
PackageUpdate packageUpdate(const QString& installed, const QString& latest);

/// 有更新可裝：已知的最新版比已安裝的新 / An update is available: the known latest is newer than the installed one.
bool hasNewerVersion(const QString& installed, const QString& latest);

/// 專案 JSON 的網址；名稱不合法時為空 / The project JSON URL; empty for an invalid name.
QString pypiProjectUrl(const QString& name);
/// 查詢一個專案的 curl 參數（不含 curl 本身）：只走 HTTPS，有逾時與大小上限；名稱不合法時為空。
/// The curl arguments (without curl itself) to look up one project: HTTPS only, with timeouts and a size cap;
/// empty for an invalid name.
QStringList pypiCurlArguments(const QString& name);
/// 專案 JSON 的大小上限 / The size cap of a project JSON.
qsizetype pypiMaxResponseBytes();

/// 已安裝套件中名稱含有查詢字串的（不分大小寫，- _ . 視為相同）/ The installed packages whose name contains
/// the query, ignoring case and treating - _ . alike.
QList<PackageInfo> filterInstalledPackages(const QList<PackageInfo>& packages, const QString& query);

/// 套件管理子命令：安裝（可指定版本）與移除；第一個元素是 pip 子命令，交給 packageCommandFor。
/// Package-manager subcommands: install (optionally a version) and uninstall; the first element is the pip
/// subcommand, passed on to packageCommandFor.
QStringList packageInstallArguments(const QString& name, const QString& version = {});
QStringList packageUninstallArguments(const QString& name);

/// 顯示 Python 位元組碼：以隔離模式（-I，不會載入專案中的同名模組）執行 dis，原始碼從標準輸入讀，
/// codeName 是錯誤訊息與 co_filename 中的檔名。
/// Show Python bytecode: runs dis in isolated mode (-I, so a module of the same name in the project is never
/// imported) on source read from standard input; codeName is the file name in messages and co_filename.
QStringList bytecodeCommand(const QString& python, const QString& codeName);

}  // namespace je
