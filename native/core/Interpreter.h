#pragma once

#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <functional>

namespace je {

/// 專案虛擬環境裡放執行檔的資料夾（存在與否都列）。
/// The folders of a project's virtual environments that hold executables, whether or not they exist.
QStringList virtualEnvBinDirs(const QString& projectRoot);

/// 執行檔的檔名：Windows 加上 .exe，其他平台不變 / An executable's file name: .exe on Windows, unchanged elsewhere.
QString executableName(const QString& base);

/// 虛擬環境裡的 Python（Windows：Scripts/python.exe，其他平台：bin/python）。
/// The Python inside a virtual environment (Scripts/python.exe on Windows, bin/python elsewhere).
QString venvPython(const QString& venvRoot);

/// 判斷檔案是否存在 / Tells whether a file exists.
using FileExists = std::function<bool(const QString& path)>;

/// 執行專案程式用的 Python：優先用專案的虛擬環境，其次是 PATH 上的 python。
/// The Python that runs the project's code: the project's virtual environment first, then python on PATH.
/// Returns an empty string when there is none.
QString findPythonInterpreter(const QString& projectRoot, const FileExists& exists, const QStringList& pathCandidates);

/// 用真實檔案系統與 PATH 的版本 / The same, against the real file system and PATH.
QString findPythonInterpreter(const QString& projectRoot);

/// 這個檔案旁邊是否真的有 Python 環境（虛擬環境或完整安裝）。Microsoft Store 的捷徑與 pyenv 的轉接程式都不是，
/// 語言伺服器收到那種路徑會回報錯誤。
/// Whether a Python environment (a virtual environment or a full installation) really surrounds this file. The Microsoft
/// Store alias and pyenv's shims have none, and a language server given such a path reports an error.
bool isPythonEnvironment(const QString& python);

/// 啟用專案虛擬環境後的環境：設好 VIRTUAL_ENV，並把它的執行檔資料夾放到 PATH 最前面。
/// 沒有虛擬環境時原樣回傳。
/// The environment with the project's virtual environment activated: VIRTUAL_ENV set and its
/// executables folder first on PATH, as PyCharm's terminal does. Unchanged when there is no venv.
QProcessEnvironment activatedEnvironment(const QProcessEnvironment& base, const QString& projectRoot,
                                         const FileExists& exists);

/// 把搜尋路徑缺少的資料夾依序補到最前面；已經在路徑上的資料夾保持原位，所以從終端機啟動時不會改變順序。
/// Put the folders a search path lacks at its front, in the given order; folders already on it keep their place, so
/// a launch from a terminal keeps its order.
QString withSearchFolders(const QString& path, const QStringList& folders);

/// macOS 登入殼層會放進 PATH、而且存在的工具資料夾（Homebrew、/etc/paths、/etc/paths.d、~/.local/bin）；
/// 從 Finder 或 Dock 啟動的程式只有系統資料夾。其他平台回傳空清單。
/// The existing tool folders a macOS login shell puts on PATH (Homebrew, /etc/paths, /etc/paths.d, ~/.local/bin); a
/// program started from the Finder or the Dock only has the system folders. Empty on other platforms.
QStringList loginToolFolders();

}  // namespace je
