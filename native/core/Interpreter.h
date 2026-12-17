#pragma once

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

}  // namespace je
