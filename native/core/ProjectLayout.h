#pragma once

#include <QStringList>

#include <optional>

namespace je {

enum class FolderRole { Content, Sources, Tests, Excluded };

struct ProjectFolder {
    QString path;
    FolderRole role;
    friend bool operator==(const ProjectFolder&, const ProjectFolder&) = default;
};

/// 專案位置與額外標記是值型別。索引保留一份快照，設定頁則編輯自己的副本。
/// The index retains a snapshot of this value while Settings edits a private copy.
class ProjectLayout {
public:
    ProjectLayout() = default;
    explicit ProjectLayout(const QString& root, const QStringList& excluded = {});

    static ProjectLayout load(const QString& root);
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
