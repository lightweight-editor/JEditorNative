#pragma once

#include "core/ProjectLayout.h"

#include <QByteArray>
#include <QDateTime>

#include <atomic>

namespace je {

struct ProjectFileChange {
    enum class Kind { NewFile, NewDirectory, Rename, Trash, Ignore };
    Kind kind;
    QString path;
    QString name = {};
    QByteArray content = {};
    QDateTime expectedModified = {};
};

struct ProjectFileResult {
    enum class Outcome { Applied, Cancelled, UnsafePath, AlreadyExists, Changed, Failed };
    Outcome outcome;
    QString destination = {};
    QString detail = {};
};

/// 專案樹的檔案操作只接受主專案中的實體路徑。呼叫端在背景執行這些磁碟操作。
/// Tree changes require real paths under the primary root. Callers run disk operations on a worker.
ProjectFileResult changeProjectFile(const ProjectLayout& project, const ProjectFileChange& change,
                                    const std::atomic_bool& cancel);

}  // namespace je
