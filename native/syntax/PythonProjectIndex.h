#pragma once

#include "core/ProjectLayout.h"
#include "core/PythonProject.h"

#include <QHash>

#include <atomic>

namespace je {

struct PythonSourceRequest {
    ProjectLayout layout;
    QStringList files;
    QHash<QString, QString> buffers;  // 絕對路徑，包含尚未落盤的檔案 / Absolute paths, including new files.
};

/// 背景專用。每次只解析一份原始碼，不匯入或執行專案的程式。
/// Workers only. Parse one source file at a time, without importing or running the project.
PythonProject indexPythonProject(const PythonSourceRequest& request, const std::atomic_bool& cancel);

}  // namespace je
