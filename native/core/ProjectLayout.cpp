#include "core/ProjectLayout.h"

#include "core/ProjectScan.h"
#include "core/Settings.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QXmlStreamReader>

#include <algorithm>
#include <array>
#include <utility>

namespace je {
namespace {

// 一般只有幾 KB / Usually a few KB.
constexpr qint64 kMaxModuleBytes = 1024 * 1024;

constexpr std::array kRoles{
    std::pair{FolderRole::Content, "content"},
    std::pair{FolderRole::Sources, "sources"},
    std::pair{FolderRole::Tests, "tests"},
};

bool same(const QString& a, const QString& b) {
    return a.compare(b, kPathCase) == 0;
}

bool below(const QString& path, const QString& parent) {
    return !parent.isEmpty() && path.size() > parent.size() && path.startsWith(parent, kPathCase)
           && (parent.endsWith(u'/') || path.at(parent.size()) == u'/');
}

bool within(const QString& path, const QString& parent) {
    return same(path, parent) || below(path, parent);
}

}  // namespace

bool isInFolder(const QString& path, const QString& folder) {
    return within(path, folder);
}

QStringList pycharmExcludedFolders(const QString& root) {
    QStringList folders;
    const QDir project(root);
    for (const QString& place : {project.filePath(QStringLiteral(".idea")), project.path()}) {
        const QStringList names = QDir(place).entryList({QStringLiteral("*.iml")}, QDir::Files);
        for (const QString& name : names) {
            QFile file(QDir(place).filePath(name));
            QXmlStreamReader reader(file.open(QIODevice::ReadOnly) ? file.read(kMaxModuleBytes) : QByteArray());
            while (!reader.atEnd()) {
                if (reader.readNext() != QXmlStreamReader::StartElement || reader.name() != u"excludeFolder") {
                    continue;
                }
                // 放在 .idea 裡的模組檔，$MODULE_DIR$ 也是指專案資料夾 / $MODULE_DIR$ means the project folder for a module file in .idea as well.
                const QString url = reader.attributes().value(u"url").toString();
                const QString start = QStringLiteral("file://$MODULE_DIR$/");
                const QString folder = url.startsWith(start) ? QDir::cleanPath(url.sliced(start.size())) : QString();
                const QStringList parts = folder.split(u'/', Qt::SkipEmptyParts);
                if (!parts.isEmpty() && parts.first() != u".." && !folders.contains(folder) && std::none_of(parts.cbegin(), parts.cend(), isIgnoredDirectory)) {
                    folders.append(folder);
                }
            }
        }
    }
    return folders;
}

ProjectLayout::ProjectLayout(const QString& root, const QStringList& excluded)
    : root_(root.isEmpty() ? QString() : QDir(root).absolutePath()) {
    for (const auto& folder : excluded) {
        mark(folder, FolderRole::Excluded);
    }
}

bool ProjectLayout::isSaved(const QString& root) {
    const auto settings = openSettings();
    return settings->contains(projectKey(root, settings_keys::kProjectFolders)) || settings->contains(projectKey(root, settings_keys::kProjectExcluded));
}

ProjectLayout ProjectLayout::load(const QString& root) {
    ProjectLayout layout(root);
    if (root.isEmpty()) {
        return layout;
    }
    if (!isSaved(root)) {
        return ProjectLayout(root, pycharmExcludedFolders(root));
    }
    const auto settings = openSettings();
    const auto bytes = settings->value(projectKey(root, settings_keys::kProjectFolders)).toByteArray();
    const auto rows = QJsonDocument::fromJson(bytes).array();
    for (const auto& value : rows) {
        const auto row = value.toObject();
        const auto role = row.value("role").toString();
        for (const auto& [kind, name] : kRoles) {
            if (role == QLatin1StringView(name)) {
                layout.mark(row.value("path").toString(), kind);
                break;
            }
        }
    }
    // 舊版的排除清單繼續有效。先知道有哪些外部根目錄，再套用它們之下的排除項目。
    // Read legacy exclusions only after the external roots that authorize them.
    const auto excluded = settings->value(projectKey(root, settings_keys::kProjectExcluded)).toStringList();
    for (const auto& path : excluded) {
        layout.mark(path, FolderRole::Excluded);
    }
    return layout;
}

void ProjectLayout::save() const {
    if (root_.isEmpty()) {
        return;
    }
    QJsonArray rows;
    const QDir project(root_);
    for (const auto& folder : folders_) {
        for (const auto& [kind, name] : kRoles) {
            if (kind == folder.role) {
                const auto path = inPrimaryRoot(folder.path) ? project.relativeFilePath(folder.path) : folder.path;
                rows.append(QJsonObject{{"role", QString::fromLatin1(name)}, {"path", path}});
                break;
            }
        }
    }
    auto settings = openSettings();
    settings->setValue(projectKey(root_, settings_keys::kProjectFolders), QJsonDocument(rows).toJson(QJsonDocument::Compact));
    settings->setValue(projectKey(root_, settings_keys::kProjectExcluded), excluded());
}

QString ProjectLayout::absolute(const QString& path) const {
    if (root_.isEmpty() || path.isEmpty()) {
        return {};
    }
    return QDir::cleanPath(QDir(root_).filePath(QDir::fromNativeSeparators(path)));
}

bool ProjectLayout::inPrimaryRoot(const QString& path) const {
    return !root_.isEmpty() && within(absolute(path), root_);
}

bool ProjectLayout::contains(const QString& path) const {
    const auto target = absolute(path);
    if (target.isEmpty()) {
        return false;
    }
    bool included = within(target, root_);
    for (const auto& folder : folders_) {
        if (!within(target, folder.path)) {
            continue;
        }
        if (folder.role == FolderRole::Excluded) {
            return false;
        }
        included = true;
    }
    return included;
}

bool ProjectLayout::hasParentRoot(const QString& path) const {
    return below(path, root_) || std::any_of(folders_.cbegin(), folders_.cend(), [&](const ProjectFolder& folder) {
        return folder.role != FolderRole::Excluded && below(path, folder.path);
    });
}

QStringList ProjectLayout::roots() const {
    QStringList paths;
    if (!root_.isEmpty()) {
        paths.append(root_);
    }
    for (const auto& folder : folders_) {
        if (folder.role != FolderRole::Excluded && !hasParentRoot(folder.path)) {
            paths.append(folder.path);
        }
    }
    return paths;
}

QStringList ProjectLayout::workspaceFolders() const {
    QStringList paths;
    if (!root_.isEmpty()) {
        paths.append(root_);
    }
    for (const auto& folder : folders_) {
        if (folder.role != FolderRole::Excluded && contains(folder.path)) {
            paths.append(folder.path);
        }
    }
    return paths;
}

QString ProjectLayout::contentRootFor(const QString& path) const {
    const auto target = absolute(path);
    QString best = inPrimaryRoot(target) ? root_ : QString();
    for (const auto& folder : folders_) {
        if (folder.role != FolderRole::Excluded && folder.path.size() > best.size() && within(target, folder.path)
            && (folder.role == FolderRole::Content || !hasParentRoot(folder.path))) {
            best = folder.path;
        }
    }
    return best;
}

QString ProjectLayout::importRootFor(const QString& path) const {
    const auto target = absolute(path);
    QString best;
    for (const auto& folder : workspaceFolders()) {
        if (folder.size() > best.size() && within(target, folder)) {
            best = folder;
        }
    }
    return best;
}

QStringList ProjectLayout::excluded() const {
    QStringList result;
    const QDir dir(root_);
    for (const auto& folder : folders_) {
        if (folder.role == FolderRole::Excluded) {
            result.append(dir.relativeFilePath(folder.path));
        }
    }
    return result;
}

std::optional<FolderRole> ProjectLayout::roleAt(const QString& path) const {
    const auto target = absolute(path);
    for (const auto& folder : folders_) {
        if (same(target, folder.path)) {
            return folder.role;
        }
    }
    return std::nullopt;
}

bool ProjectLayout::mark(const QString& path, FolderRole role) {
    const auto target = absolute(path);
    if (target.isEmpty() || within(root_, target) || target.contains(QChar::Null)
        || (role != FolderRole::Excluded && target.contains(QDir::listSeparator()))) {
        return false;
    }
    // 相對路徑不得擴大專案範圍。外部根目錄必須由使用者明確選取絕對路徑。
    // Relative entries cannot expand the project. External roots require an explicit absolute path.
    if (role == FolderRole::Excluded) {
        if (!hasParentRoot(target)) {
            return false;
        }
    } else if (!below(target, root_) && (QDir::isRelativePath(path) || QDir(target).isRoot())) {
        return false;
    }
    for (auto& folder : folders_) {
        if (same(target, folder.path)) {
            folder.role = role;
            return true;
        }
    }
    folders_.append({target, role});
    return true;
}

bool ProjectLayout::remove(const QString& path) {
    const auto target = absolute(path);
    // 移除外部根目錄也撤銷其下所有標記，避免下次掃描又讀取已移除的目錄。
    // Detaching an external tree also revokes every nested mark that could bring it back.
    const bool detach = !hasParentRoot(target) && roleAt(target).has_value();
    return folders_.removeIf([&](const ProjectFolder& folder) {
        return same(folder.path, target) || (detach && below(folder.path, target));
    }) > 0;
}

bool ProjectLayout::relocate(const QString& from, const QString& to) {
    const auto source = absolute(from);
    const auto target = absolute(to);
    if (source.isEmpty() || !below(source, root_) || (!target.isEmpty() && !below(target, root_))) {
        return false;
    }
    bool changed = false;
    for (auto& folder : folders_) {
        if (within(folder.path, source)) {
            folder.path = target.isEmpty() ? QString() : target + folder.path.mid(source.size());
            changed = true;
        }
    }
    folders_.removeIf([](const ProjectFolder& folder) { return folder.path.isEmpty(); });
    return changed;
}

}  // namespace je
