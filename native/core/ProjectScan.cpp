#include "core/ProjectScan.h"

#include "core/LspTypes.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QMap>
#include <QSet>
#include <QTimeZone>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr qsizetype kProgressInterval = 64;

bool isCancelled(const std::atomic_bool* cancel) {
    return cancel != nullptr && cancel->load();
}

quint64 stampOf(const QFileInfo& file) {
    return qHashMulti(0, file.lastModified(QTimeZone::UTC).toMSecsSinceEpoch(), file.size());
}

bool isBefore(const QString& left, const QString& right) {
    return left.compare(right, Qt::CaseInsensitive) < 0;
}

// 清單要排序，標記得跟著一起換位置 / The list gets sorted, and the stamps have to move along.
void sortWithStamps(ProjectFiles& files) {
    QList<std::pair<QString, quint64>> entries;
    entries.reserve(files.all.size());
    for (qsizetype i = 0; i < files.all.size(); ++i) {
        entries.append({std::move(files.all[i]), files.stamps[i]});
    }
    std::sort(entries.begin(), entries.end(), [](const auto& left, const auto& right) { return isBefore(left.first, right.first); });
    for (qsizetype i = 0; i < entries.size(); ++i) {
        files.all[i] = std::move(entries[i].first);
        files.stamps[i] = entries[i].second;
    }
}

struct Entry {
    QString path;
    FolderRole role = FolderRole::Content;
    quint64 stamp = 0;
};

QSet<QString> markedFolders(const ProjectLayout& layout) {
    QSet<QString> marked;
    for (const ProjectFolder& folder : layout.folders()) {
        marked.insert(folder.path.toLower());
    }
    return marked;
}

// 使用者標記的資料夾；連結與被排除的不算 / The folders the user marked, without links and those that are excluded.
QList<ProjectFolder> markedRoots(const ProjectLayout& layout, const std::atomic_bool* cancel) {
    QList<ProjectFolder> result;
    // 排除的上層不能被更深的標記繞過 / Nested roots cannot bypass an enclosing exclusion.
    for (const ProjectFolder& folder : layout.folders()) {
        if (isCancelled(cancel)) {
            return {};
        }
        if (folder.role != FolderRole::Excluded && layout.contains(folder.path)) {
            const QFileInfo entry(folder.path);
            // 用 pathKey 比較，macOS 暫存資料夾 /var → /private/var 這類系統連結才不會被當成使用者連結
            // Compare keys so a macOS system link such as /var → /private/var is not taken for a user's link.
            if (entry.isDir() && !entry.isSymLink() && !entry.isJunction()
                && pathKey(entry.canonicalFilePath()).compare(pathKey(folder.path), Qt::CaseInsensitive) == 0) {
                result.append(folder);
            }
        }
    }
    return result;
}

/// 走過 pending 裡的資料夾；子根目錄各自掃一次，父目錄在交界處停下。取消時回傳 false。
/// Walks the folders in pending. Each parent stops at the next mark, so nested roots are scanned once. Returns false when cancelled.
bool walk(const ProjectLayout& layout, QList<ProjectFolder> pending, qsizetype limit, const std::atomic_bool* cancel, const std::function<void(Entry)>& found) {
    const QDir root(layout.root());
    const QString source = root.filePath(QStringLiteral("src"));
    const QSet<QString> boundaries = markedFolders(layout);
    qsizetype count = 0;
    while (!pending.isEmpty() && count < limit) {
        const ProjectFolder folder = pending.takeLast();
        QDirIterator entries(folder.path, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
        while (count < limit && entries.hasNext()) {
            if (isCancelled(cancel)) {
                return false;
            }
            const QFileInfo entry = entries.nextFileInfo();
            if (entry.isSymLink() || entry.isJunction()) {
                continue;
            }
            const QString path = entry.absoluteFilePath();
            if (!entry.isDir()) {
                found({root.relativeFilePath(path), folder.role, stampOf(entry)});
                ++count;
            } else if (!isIgnoredDirectory(entry.fileName()) && !boundaries.contains(path.toLower())) {
                pending.append({path, path.compare(source, Qt::CaseInsensitive) == 0 ? FolderRole::Sources : folder.role});
            }
        }
    }
    return !isCancelled(cancel);
}

QStringList* scopeOf(ProjectFiles& files, FolderRole role) {
    return role == FolderRole::Sources ? &files.sources : role == FolderRole::Tests ? &files.tests : nullptr;
}

QString keyOf(const QString& relative) {
    return kPathCase == Qt::CaseInsensitive ? relative.toLower() : relative;
}

/// 把有動靜的路徑套用到清單上。後來的動靜蓋過先前的 / Applies touched paths to a list. A later one overrides an earlier one.
class Updater {
public:
    Updater(const ProjectLayout& layout, const ProjectFiles& before, qsizetype limit, const std::atomic_bool* cancel)
        : layout_(layout), before_(before), root_(layout.root()), limit_(limit), cancel_(cancel) {}

    void look(const QString& touched) {
        const bool appeared = touched.endsWith(u'/');
        const QString path = appeared ? touched.chopped(1) : touched;
        const QFileInfo info(path);
        const bool isLink = info.isSymLink() || info.isJunction();
        // 裡面的檔案變了，資料夾自己也會有動靜；那些檔案各自會說 / A folder stirs when a file in it changes, and that file speaks for itself.
        if (!appeared && !isLink && info.isDir()) {
            return;
        }
        const QString relative = root_.relativeFilePath(path);
        if (relative == u".") {
            return;
        }
        forget(relative);
        if (isLink || !info.exists()) {
            return;
        }
        if (!info.isDir()) {
            if (const auto role = folderRole(layout_, info.absolutePath())) {
                found_.insert(keyOf(relative), {relative, *role, stampOf(info)});
            }
        } else if (const auto role = folderRole(layout_, path)) {
            QList<ProjectFolder> folders = markedRoots(layout_, cancel_);
            folders.removeIf([&path](const ProjectFolder& each) { return !isInFolder(each.path, path) || isInFolder(path, each.path); });
            folders.append({path, *role});
            walk(layout_, folders, limit_, cancel_, [this](Entry entry) { found_.insert(keyOf(entry.path), std::move(entry)); });
        }
    }

    ProjectUpdate finish() {
        ProjectUpdate update{before_, {}};
        QSet<qsizetype> deleted;
        for (const qsizetype row : std::as_const(gone_)) {
            const QString& path = before_.all.at(row);
            const auto now = found_.constFind(keyOf(path));
            if (now == found_.cend() || now->path != path) {
                deleted.insert(row);
                update.changes.deleted.append(path);
                continue;
            }
            if (now->stamp != before_.stamps.at(row)) {
                update.files.stamps[row] = now->stamp;
                update.changes.changed.append(path);
            }
            found_.erase(now);
        }
        // 和全部重掃一樣不超過上限 / Within the limit, like a full scan.
        const qsizetype room = std::max<qsizetype>(limit_ - before_.all.size() + deleted.size(), 0);
        QList<Entry> created = found_.values();
        created.resize(std::min(created.size(), room));
        std::sort(created.begin(), created.end(), [](const Entry& a, const Entry& b) { return isBefore(a.path, b.path); });
        for (const Entry& entry : std::as_const(created)) {
            update.changes.created.append(entry.path);
        }
        for (QStringList* list : {&update.changes.changed, &update.changes.deleted}) {
            list->sort(Qt::CaseInsensitive);
        }
        if (!deleted.isEmpty() || !created.isEmpty()) {
            merge(update.files, deleted, created);
        }
        return update;
    }

private:
    /// 忘掉這個路徑，以及它是資料夾時底下的全部 / Forgets this path, and everything below when it was a folder.
    void forget(const QString& relative) {
        const auto own = std::equal_range(before_.all.cbegin(), before_.all.cend(), relative, isBefore);
        for (auto it = own.first; it != own.second; ++it) {
            if (it->compare(relative, kPathCase) == 0) {
                gone_.insert(it - before_.all.cbegin());
            }
        }
        const QString below = relative + u'/';
        for (auto it = std::lower_bound(before_.all.cbegin(), before_.all.cend(), below, isBefore); it != before_.all.cend() && it->startsWith(below, Qt::CaseInsensitive); ++it) {
            if (it->startsWith(below, kPathCase)) {
                gone_.insert(it - before_.all.cbegin());
            }
        }
        found_.remove(keyOf(relative));
        const QString key = keyOf(below);
        for (auto it = found_.lowerBound(key); it != found_.end() && it.key().startsWith(key);) {
            it = found_.erase(it);
        }
    }

    static void merge(ProjectFiles& files, const QSet<qsizetype>& deleted, const QList<Entry>& created) {
        ProjectFiles merged;
        merged.all.reserve(files.all.size() - deleted.size() + created.size());
        merged.stamps.reserve(merged.all.capacity());
        QSet<QString> lost;
        auto next = created.cbegin();
        const auto take = [&merged](const QString& path, quint64 stamp) {
            merged.all.append(path);
            merged.stamps.append(stamp);
        };
        for (qsizetype row = 0; row < files.all.size(); ++row) {
            const QString& path = files.all.at(row);
            for (; next != created.cend() && isBefore(next->path, path); ++next) {
                take(next->path, next->stamp);
            }
            if (deleted.contains(row)) {
                lost.insert(path);
            } else {
                take(path, files.stamps.at(row));
            }
        }
        for (; next != created.cend(); ++next) {
            take(next->path, next->stamp);
        }
        for (const FolderRole role : {FolderRole::Sources, FolderRole::Tests}) {
            QStringList& list = *scopeOf(merged, role);
            list = std::move(*scopeOf(files, role));
            if (!lost.isEmpty()) {
                list.removeIf([&lost](const QString& path) { return lost.contains(path); });
            }
            const qsizetype size = list.size();
            for (const Entry& entry : created) {
                if (entry.role == role) {
                    list.append(entry.path);
                }
            }
            std::inplace_merge(list.begin(), list.begin() + size, list.end(), isBefore);
        }
        files = std::move(merged);
    }

    const ProjectLayout& layout_;
    const ProjectFiles& before_;
    QDir root_;
    qsizetype limit_;
    const std::atomic_bool* cancel_;
    QSet<qsizetype> gone_;
    QMap<QString, Entry> found_;
};

}  // namespace

bool isIgnoredDirectory(const QString& name) {
    static const QSet<QString> ignored = {
        ".git", ".hg", ".svn", ".venv", "venv", "env", "node_modules", "__pycache__",
        ".mypy_cache", ".pytest_cache", ".ruff_cache", ".tox", ".nox", ".idea", ".vs",
        ".vscode", "build", "dist", ".eggs", ".cache",
    };
    return ignored.contains(name) || name.endsWith(".egg-info");
}

std::optional<FolderRole> folderRole(const ProjectLayout& layout, const QString& folder) {
    if (!layout.contains(folder)) {
        return std::nullopt;
    }
    ProjectFolder nearest{isInFolder(folder, layout.root()) ? layout.root() : QString(), FolderRole::Content};
    for (const ProjectFolder& each : layout.folders()) {
        if (each.role != FolderRole::Excluded && each.path.size() > nearest.path.size() && isInFolder(folder, each.path)) {
            nearest = each;
        }
    }
    const QList<QStringView> names = QStringView(folder).sliced(nearest.path.size()).split(u'/', Qt::SkipEmptyParts);
    if (std::any_of(names.cbegin(), names.cend(), [](QStringView name) { return isIgnoredDirectory(name.toString()); })) {
        return std::nullopt;
    }
    const bool isSource = nearest.path == layout.root() && !names.isEmpty() && names.first().compare(u"src", Qt::CaseInsensitive) == 0;
    return isSource ? FolderRole::Sources : nearest.role;
}

ProjectFiles scanProject(const ProjectLayout& layout, int limit, const std::atomic_bool* cancel, const std::function<void(int)>& progress) {
    ProjectFiles result;
    if (layout.root().isEmpty() || isCancelled(cancel)) {
        return result;
    }
    QList<ProjectFolder> folders = markedRoots(layout, cancel);
    folders.append({layout.root(), FolderRole::Content});
    const bool finished = walk(layout, folders, limit, cancel, [&result, &progress](const Entry& entry) {
        result.all.append(entry.path);
        result.stamps.append(entry.stamp);
        if (QStringList* scope = scopeOf(result, entry.role)) {
            scope->append(entry.path);
        }
        if (progress && result.all.size() % kProgressInterval == 0) {
            progress(static_cast<int>(result.all.size()));
        }
    });
    if (!finished) {
        return {};
    }
    if (progress) {
        progress(static_cast<int>(result.all.size()));
    }
    sortWithStamps(result);
    for (QStringList* list : {&result.sources, &result.tests}) {
        if (isCancelled(cancel)) {
            return {};
        }
        list->sort(Qt::CaseInsensitive);
    }
    return result;
}

ProjectChanges compareProjectFiles(const ProjectFiles& before, const ProjectFiles& after) {
    ProjectChanges changes;
    QHash<QStringView, quint64> known;
    known.reserve(before.all.size());
    for (qsizetype i = 0; i < before.all.size(); ++i) {
        known.insert(before.all[i], before.stamps.value(i));
    }
    for (qsizetype i = 0; i < after.all.size(); ++i) {
        const auto found = known.constFind(after.all[i]);
        if (found == known.cend()) {
            changes.created.append(after.all[i]);
            continue;
        }
        if (*found != after.stamps.value(i)) {
            changes.changed.append(after.all[i]);
        }
        known.erase(found);
    }
    for (auto left = known.keyBegin(); left != known.keyEnd(); ++left) {
        changes.deleted.append(left->toString());
    }
    changes.deleted.sort(Qt::CaseInsensitive);
    return changes;
}

ProjectUpdate updateProjectFiles(const ProjectLayout& layout, const ProjectFiles& before, const QStringList& touched, int limit, const std::atomic_bool* cancel) {
    Updater updater(layout, before, limit, cancel);
    for (const QString& path : touched) {
        if (isCancelled(cancel)) {
            return {before, {}};
        }
        updater.look(path);
    }
    return updater.finish();
}

QStringList scanProjectFiles(const QString& root, int limit, const std::atomic_bool* cancel, const QStringList& excluded) {
    return scanProjectFiles(ProjectLayout(root, excluded), limit, cancel);
}

QStringList scanProjectFiles(const ProjectLayout& layout, int limit, const std::atomic_bool* cancel) {
    return scanProject(layout, limit, cancel).all;
}

}  // namespace je
