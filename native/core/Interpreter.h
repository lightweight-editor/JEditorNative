#pragma once

#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <functional>

namespace je {

/// 專案虛擬環境裡放執行檔的資料夾（存在與否都列）。
/// The folders of a project's virtual environments that hold executables, whether or not they exist.
QStringList virtualEnvBinDirs(const QString& projectRoot);

/// 判斷檔案是否存在 / Tells whether a file exists.
using FileExists = std::function<bool(const QString& path)>;

/// 執行專案程式用的 Python：優先用專案的虛擬環境，其次是 PATH 上的 python。
/// The Python that runs the project's code: the project's virtual environment first, then python on PATH.
/// Returns an empty string when there is none.
QString findPythonInterpreter(const QString& projectRoot, const FileExists& exists, const QStringList& pathCandidates);

/// 用真實檔案系統與 PATH 的版本 / The same, against the real file system and PATH.
QString findPythonInterpreter(const QString& projectRoot);

/// 啟用專案虛擬環境後的環境：設好 VIRTUAL_ENV，並把它的執行檔資料夾放到 PATH 最前面。
/// 沒有虛擬環境時原樣回傳。
/// The environment with the project's virtual environment activated: VIRTUAL_ENV set and its
/// executables folder first on PATH, as PyCharm's terminal does. Unchanged when there is no venv.
QProcessEnvironment activatedEnvironment(const QProcessEnvironment& base, const QString& projectRoot,
                                         const FileExists& exists);

}  // namespace je
