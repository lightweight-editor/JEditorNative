#pragma once

#include <QStringList>

#include <optional>

namespace je {

enum class FolderRole { Content, Sources, Tests, Excluded };

/// 檔案系統分不分大小寫 / Whether the file system tells upper from lower case.
#ifdef Q_OS_WIN
inline constexpr Qt::CaseSensitivity kPathCase = Qt::CaseInsensitive;
#else
inline constexpr Qt::CaseSensitivity kPathCase = Qt::CaseSensitive;
#endif

/// path 就是 folder 或在它底下；兩個都是整理過的絕對路徑 / path is folder or below it. Both are clean absolute paths.
bool isInFolder(const QString& path, const QString& folder);

struct ProjectFolder {
    QString path;
    FolderRole role;
    friend bool operator==(const ProjectFolder&, const ProjectFolder&) = default;
};

/// PyCharm 專案檔（.idea 或專案資料夾裡的 .iml）排除的資料夾，相對於 root。本來就會略過的不列。
/// The folders that PyCharm's project file (.iml, in .idea or the project folder) excludes, relative to root. Those skipped anyway are
/// left out.
QStringList pycharmExcludedFolders(const QString& root);

/// 專案位置與額外標記是值型別。索引保留一份快照，設定頁則編輯自己的副本。
/// The index retains a snapshot of this value while Settings edits a private copy.
class ProjectLayout {
public:
    ProjectLayout() = default;
    explicit ProjectLayout(const QString& root, const QStringList& excluded = {});

    /// 使用者還沒有在這裡標記過資料夾時，沿用 PyCharm 排除的 / As long as the user has marked no folder here, PyCharm's exclusions are used.
    static ProjectLayout load(const QString& root);
    /// 使用者在這裡標記過資料夾 / The user has marked folders here.
    static bool isSaved(const QString& root);
    void save() const;

    const QString& root() const { return root_; }
    const QList<ProjectFolder>& folders() const { return folders_; }
    QStringList roots() const;
    QStringList workspaceFolders() const;
    QString contentRootFor(const QString& path) const;
    QString importRootFor(const QString& path) const;
    QStringList excluded() const;
    std::optional<FolderRole> roleAt(const QString& path) const;
    bool contains(const QString& path) const;
    bool inPrimaryRoot(const QString& path) const;

    bool mark(const QString& path, FolderRole role);
    bool remove(const QString& path);
    bool relocate(const QString& from, const QString& to);

    friend bool operator==(const ProjectLayout&, const ProjectLayout&) = default;

private:
    QString absolute(const QString& path) const;
    bool hasParentRoot(const QString& path) const;

    QString root_;
    QList<ProjectFolder> folders_;
};

}  // namespace je
