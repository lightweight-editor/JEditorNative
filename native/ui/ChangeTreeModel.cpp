#include "ui/ChangeTreeModel.h"

#include "ui/Theme.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <algorithm>

namespace je {

namespace {

QColor colourFor(const GitFileStatus& file) {
    const auto& theme = currentTheme();
    if (file.conflicted) {
        return theme.errorUnderline;
    }
    if (file.untracked) {
        return QColor(0xd1, 0x67, 0x5a);
    }
    if (file.isAdded()) {
        return theme.vcsAdded.lighter();
    }
    return file.index == 'D' || file.worktree == 'D' ? theme.mutedForeground : theme.infoUnderline;
}

QString moduleOf(const QString& root, const QString& path, QHash<QString, QString>& cache) {
    if (path == QStringLiteral(".")) {
        return QFileInfo(root).fileName();
    }
    if (cache.contains(path)) {
        return cache.value(path);
    }
    const QDir directory(QDir(root).filePath(path));
    const bool marker = directory.exists("pyproject.toml") || directory.exists("setup.py") ||
        directory.exists("CMakeLists.txt") || directory.exists("package.json") || directory.exists("Cargo.toml");
    const auto module = marker || !path.contains(u'/') ? path : moduleOf(root, path.section(u'/', 0, -2), cache);
    cache.insert(path, module);
    return module;
}

QString hunkKey(const QString& path, const HunkAssignment& hunk) {
    return path + u'\0' + QString::fromLatin1(hunk.id.toHex()) + u'/' + QString::number(hunk.start);
}

}  // namespace

int ChangeTree::append(int parent, Row row) {
    const int id = static_cast<int>(rows.size());
    row.parent = parent;
    row.ordinal = static_cast<int>(rows.at(parent).children.size());
    rows[parent].children.append(id);
    rows.append(std::move(row));
    return id;
}

void ChangeTree::addFile(int parent, int index, const FileAssignment& assignment) {
    const auto& file = files.at(index);
    const QFileInfo info(file.path);
    Row row;
    row.file = index;
    row.text = info.fileName();
    row.directory = info.path() == QStringLiteral(".") ? QString() : info.path();
    row.key = file.path;
    const bool checked = checks.value(file.path, !file.untracked && !file.conflicted);
    if (assignment.hunks.isEmpty()) {
        row.count = 1;
        row.checked = checked ? 1 : 0;
        append(parent, std::move(row));
        return;
    }
    const int id = append(parent, std::move(row));
    for (int i = 0; i < assignment.hunks.size(); ++i) {
        const auto& hunk = assignment.hunks.at(i);
        if (hunk.list != visibleList) {
            continue;
        }
        Row part;
        part.file = index;
        part.hunk = i;
        part.key = hunkKey(file.path, hunk);
        part.count = 1;
        part.checked = checks.value(part.key, checked) ? 1 : 0;
        part.text = hunk.count == 0 ? QCoreApplication::translate("CommitPanel", "Deletion after line %1").arg(hunk.start)
            : QCoreApplication::translate("CommitPanel", "Lines %1–%2").arg(hunk.start).arg(hunk.start + hunk.count - 1);
        append(id, std::move(part));
    }
}

void ChangeTree::build(const ChangeFilter& filter) {
    reconciled = lists.reconcile(files);
    visibleList = lists.names().contains(filter.list) ? filter.list : lists.active();
    QHash<QString, QString> modules;
    QHash<QString, int> groups;
    for (int i = 0; i < files.size(); ++i) {
        const auto& file = files.at(i);
        const auto assignment = lists.file(file.path);
        const bool belongs = assignment.hunks.isEmpty() ? assignment.list == visibleList :
            std::any_of(assignment.hunks.cbegin(), assignment.hunks.cend(),
                        [this](const HunkAssignment& h) { return h.list == visibleList; });
        if (!belongs || (file.untracked && !filter.untracked) ||
            !file.path.contains(filter.query, Qt::CaseInsensitive)) {
            continue;
        }
        const QString kind = file.conflicted ? QCoreApplication::translate("CommitPanel", "Merge Conflicts")
            : file.untracked ? QCoreApplication::translate("CommitPanel", "Unversioned Files")
                             : QCoreApplication::translate("CommitPanel", "Changes");
        QStringList labels{kind};
        const QString directory = QFileInfo(file.path).path();
        if (filter.modules) {
            labels.append(moduleOf(filter.root, directory, modules));
        }
        if (filter.directories) {
            labels.append(directory);
        }
        int parent = 0;
        for (const auto& label : labels) {
            const auto key = QString::number(parent) + u'/' + label;
            if (!groups.contains(key)) {
                Row row;
                row.text = label;
                groups.insert(key, append(parent, std::move(row)));
            }
            parent = groups.value(key);
        }
        addFile(parent, i, assignment);
    }
    for (int i = static_cast<int>(rows.size()) - 1; i > 0; --i) {
        const auto& row = rows.at(i);
        rows[row.parent].count += row.count;
        rows[row.parent].checked += row.checked;
    }
}

ChangeTreeModel::ChangeTreeModel(QObject* parent) : QAbstractItemModel(parent) {}

void ChangeTreeModel::reset(ChangeTree tree) {
    beginResetModel();
    tree_ = std::move(tree);
    endResetModel();
}

QModelIndex ChangeTreeModel::rowIndex(int id) const {
    return id > 0 ? createIndex(tree_.rows.at(id).ordinal, 0, quintptr(id)) : QModelIndex{};
}

QModelIndex ChangeTreeModel::index(int row, int column, const QModelIndex& parent) const {
    if (!hasIndex(row, column, parent)) {
        return {};
    }
    const auto id = tree_.rows.at(parent.internalId()).children.at(row);
    return createIndex(row, column, quintptr(id));
}

QModelIndex ChangeTreeModel::parent(const QModelIndex& index) const {
    return index.isValid() ? rowIndex(tree_.rows.at(index.internalId()).parent) : QModelIndex{};
}

int ChangeTreeModel::rowCount(const QModelIndex& parent) const {
    return parent.column() > 0 ? 0 : static_cast<int>(tree_.rows.at(parent.internalId()).children.size());
}

QVariant ChangeTreeModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const auto& row = tree_.rows.at(index.internalId());
    if (role == Qt::DisplayRole) {
        if (index.column() == 0) {
            return row.text;
        }
        return row.file < 0 ? QString::number(row.count) : row.directory;
    }
    if (role == Qt::CheckStateRole && index.column() == 0) {
        return row.checked == 0 ? Qt::Unchecked : row.checked == row.count ? Qt::Checked : Qt::PartiallyChecked;
    }
    if (row.file < 0) {
        return {};
    }
    const auto& file = tree_.files.at(row.file);
    if (role == Qt::ToolTipRole) {
        return file.originalPath.isEmpty() ? file.path : file.originalPath + QStringLiteral(" → ") + file.path;
    }
    if (role == Qt::ForegroundRole) {
        return index.column() == 0 && row.hunk < 0 ? colourFor(file) : currentTheme().mutedForeground;
    }
    return {};
}

Qt::ItemFlags ChangeTreeModel::flags(const QModelIndex& index) const {
    auto flags = QAbstractItemModel::flags(index);
    return index.column() == 0 ? flags | Qt::ItemIsUserCheckable : flags;
}

void ChangeTreeModel::setChecked(int id, bool checked) {
    auto& row = tree_.rows[id];
    row.checked = checked ? row.count : 0;
    if (row.children.isEmpty()) {
        tree_.checks.insert(row.key, checked);
    } else {
        for (const int child : std::as_const(row.children)) {
            setChecked(child, checked);
        }
        emit dataChanged(rowIndex(row.children.first()), rowIndex(row.children.last()), {Qt::CheckStateRole});
    }
}

bool ChangeTreeModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (!index.isValid() || index.column() != 0 || role != Qt::CheckStateRole) {
        return false;
    }
    int id = static_cast<int>(index.internalId());
    const auto before = tree_.rows.at(id).checked;
    setChecked(id, value.toInt() == Qt::Checked);
    const auto delta = tree_.rows.at(id).checked - before;
    while (id > 0) {
        emit dataChanged(rowIndex(id), rowIndex(id), {Qt::CheckStateRole});
        id = tree_.rows.at(id).parent;
        tree_.rows[id].checked += delta;
    }
    return true;
}

void ChangeTreeModel::collect(int id, QSet<int>& rows) const {
    if (rows.contains(id)) {
        return;
    }
    rows.insert(id);
    for (const auto child : tree_.rows.at(id).children) {
        collect(child, rows);
    }
}

QList<GitSelection> ChangeTreeModel::selection(const QModelIndexList& selected, bool checkedOnly) const {
    QSet<int> included;
    for (const auto& index : selected) {
        collect(static_cast<int>(index.internalId()), included);
    }
    QList<GitSelection> result;
    for (int i = 1; i < tree_.rows.size(); ++i) {
        const auto& row = tree_.rows.at(i);
        if (!row.children.isEmpty() || (checkedOnly ? row.checked == 0 : !included.contains(i))) {
            continue;
        }
        const auto& file = tree_.files.at(row.file);
        if (result.isEmpty() || result.constLast().path != file.path) {
            result.append(GitSelection{file.path, tree_.lists.file(file.path).fingerprint, {}});
        }
        if (row.hunk >= 0) {
            result.last().hunks.insert(row.hunk);
        }
    }
    return result;
}

QList<GitFileStatus> ChangeTreeModel::entries(const QModelIndexList& selected) const {
    QSet<QString> paths;
    for (const auto& item : selection(selected, false)) {
        paths.insert(item.path);
    }
    QList<GitFileStatus> result;
    for (const auto& file : tree_.files) {
        if (paths.contains(file.path)) {
            result.append(file);
        }
    }
    return result;
}

GitFileStatus ChangeTreeModel::file(const QModelIndex& index) const {
    return index.isValid() ? tree_.files.value(tree_.rows.at(index.internalId()).file) : GitFileStatus{};
}

}  // namespace je
