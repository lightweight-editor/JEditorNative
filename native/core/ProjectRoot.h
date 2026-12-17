#pragma once

#include "core/Interpreter.h"

#include <QString>
#include <QStringList>

namespace je {

/// 標示專案根目錄的檔案或資料夾 / The files and folders that mark a project's root.
const QStringList& projectMarkers();

/// 從 startDir 往上找第一個含有專案標記的資料夾，找不到時回傳 startDir（像 PyCharm 開單一檔案時）。
/// Walk up from startDir to the first folder holding a project marker; startDir itself when none
/// does (as PyCharm does when opening a single file).
QString findProjectRoot(const QString& startDir, const FileExists& exists);

/// 用真實檔案系統的版本 / The same, against the real file system.
QString findProjectRoot(const QString& startDir);

}  // namespace je
