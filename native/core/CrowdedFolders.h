#pragma once

#include "core/GitWorker.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// 裝了很多檔案的資料夾 / A folder that holds a great many files.
struct CrowdedFolder {
    /// 相對於專案 / Relative to the project.
    QString path;
    int files = 0;

    bool operator==(const CrowdedFolder&) const = default;
};

/// 連同子資料夾至少有這麼多檔案的資料夾，上層在前 / Folders with at least this many files, subfolders included. Parents come first.
QList<CrowdedFolder> crowdedFolders(const QStringList& files, int atLeast);
/// 其中 Git 忽略的，只留最上層的。會執行 git 並等它結束，只能在工作執行緒呼叫。
/// Those of them that Git ignores, the outermost only. Runs git and waits for it, so call it on a worker only.
QList<CrowdedFolder> ignoredByGit(const GitContext& git, const QList<CrowdedFolder>& folders);

}  // namespace je
