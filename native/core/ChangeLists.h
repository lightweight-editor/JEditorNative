#pragma once

#include "core/GitParse.h"
#include "core/GitPatch.h"

#include <QHash>

namespace je {

struct HunkAssignment {
    QString list;
    QByteArray id;
    int start;
    int count;
    bool operator==(const HunkAssignment&) const = default;
};

struct FileAssignment {
    QString list;
    QByteArray fingerprint;
    QList<HunkAssignment> hunks;
    bool operator==(const FileAssignment&) const = default;
};

/// 清單只是本機分類。建立、移動或刪除一律不碰 Git 索引。
/// Lists are local organization. Creating, moving and deleting never write the Git index.
class ChangeLists {
public:
    const QStringList& names() const { return names_; }
    const QString& active() const { return active_; }
    FileAssignment file(const QString& path) const { return files_.value(path); }

    bool create(const QString& name);
    bool activate(const QString& name);
    bool rename(const QString& name, const QString& replacement);
    bool remove(const QString& name, const QString& destination);
    bool reconcile(const QList<GitFileStatus>& changes);
    void ensureFile(const QString& path);
    bool moveFiles(const QStringList& paths, const QString& destination);
    bool moveHunks(const GitPatch& patch, const QSet<int>& indexes, const QString& destination);
    bool moveAssigned(const QString& path, const QSet<int>& indexes, const QString& destination);
    bool afterCommit(const GitPatch& remaining, const QSet<int>& committed);

    QByteArray serialize() const;
    static ChangeLists deserialize(const QByteArray& bytes);

private:
    bool canName(const QString& name, const QString& except = {}) const;
    void replaceList(const QString& from, const QString& to);

    QStringList names_{QStringLiteral("Default")};
    QString active_ = names_.first();
    QHash<QString, FileAssignment> files_;
};

}  // namespace je
