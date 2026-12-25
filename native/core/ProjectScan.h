#pragma once

#include "core/ProjectLayout.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <optional>

namespace je {

/// 掃描時略過的資料夾（版本控制、虛擬環境、快取、建置輸出）。
/// Folders skipped while scanning: version control, virtual environments, caches, build output.
bool isIgnoredDirectory(const QString& name);

/// 這個資料夾裡的檔案算不算專案的檔案，以及算哪一種；略過與排除的是空的。只看路徑，不讀磁碟。
/// Whether files in this folder belong to the project, and as what. Empty for skipped and excluded ones. Looks at the path only.
std::optional<FolderRole> folderRole(const ProjectLayout& layout, const QString& folder);

/// 路徑字串共享儲存空間，GUI 切換範圍只換清單，不需要重新篩過每個檔案。
/// Scope lists share their path strings. Switching scopes on the GUI never walks the files.
struct ProjectFiles {
    QStringList all;
    QStringList sources;
    QStringList tests;
    /// 和 all 同順序：每個檔案的時間與大小合成的 8 個位元組，用來看出外部修改。
    /// In the order of all: eight bytes per file from its time and size, to notice changes made elsewhere.
    QList<quint64> stamps;
};

/// 兩次掃描之間的差別（相對路徑）/ What differs between two scans, as relative paths.
struct ProjectChanges {
    QStringList created;
    QStringList changed;
    QStringList deleted;

    bool isEmpty() const { return created.isEmpty() && changed.isEmpty() && deleted.isEmpty(); }
    qsizetype size() const { return created.size() + changed.size() + deleted.size(); }
};

/// 監看資料夾得知的動靜 / What watching the folder has told.
struct TouchedPaths {
    /// 絕對路徑，以 / 分隔。最後有 / 的是剛出現的，可能是一整個資料夾
    /// Absolute, separated by '/'. One that ends in '/' has just appeared and may be a whole folder.
    QStringList paths;
    /// 漏了一些，或沒有在看，要全部比對才知道 / Some were missed or nobody was watching, so only comparing everything tells.
    bool isIncomplete = false;
};

struct ProjectUpdate {
    ProjectFiles files;
    ProjectChanges changes;
};

/// 列出專案裡的檔案（相對路徑，以 / 分隔），最多 limit 個；cancel 為真時提早結束。
/// List '/'-separated project files up to limit, stopping as soon as cancel is set.
QStringList scanProjectFiles(const QString& root, int limit, const std::atomic_bool* cancel = nullptr, const QStringList& excluded = {});
QStringList scanProjectFiles(const ProjectLayout& layout, int limit, const std::atomic_bool* cancel = nullptr);
ProjectFiles scanProject(const ProjectLayout& layout, int limit, const std::atomic_bool* cancel, const std::function<void(int)>& progress = {});

ProjectChanges compareProjectFiles(const ProjectFiles& before, const ProjectFiles& after);

/// 只看有動靜的路徑，結果和全部重掃相同。十萬個檔案重掃一次要好幾秒，而代理工作時每秒都有檔案在變。
/// Looks only at the paths that were touched, with the same result as scanning everything. With a hundred thousand files a scan takes
/// seconds, and files change every second while an agent works.
ProjectUpdate updateProjectFiles(const ProjectLayout& layout, const ProjectFiles& before, const QStringList& touched, int limit,
                                 const std::atomic_bool* cancel = nullptr);

}  // namespace je
