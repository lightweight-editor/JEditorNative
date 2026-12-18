#include "core/ChangeLists.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace je {

namespace {

constexpr qsizetype kMaxNameLength = 120;
// 指紋與區塊識別碼都是 SHA-256 / Fingerprints and hunk ids are SHA-256 digests.
constexpr qsizetype kDigestBytes = 32;

void collapse(FileAssignment& file) {
    if (file.hunks.isEmpty()) {
        return;
    }
    const auto first = file.hunks.constFirst().list;
    if (std::all_of(file.hunks.cbegin(), file.hunks.cend(),
                    [&first](const HunkAssignment& hunk) { return hunk.list == first; })) {
        file = {first, {}, {}};
    }
}

HunkAssignment assignment(const GitHunk& hunk, const QString& list) {
    return {list, hunk.id, hunk.start, hunk.count};
}

FileAssignment readFile(const QJsonObject& data, const QStringList& names) {
    FileAssignment file{data["list"].toString(), QByteArray::fromHex(data["sha"].toString().toLatin1()), {}};
    const auto hunks = data["hunks"].toArray();
    if (!names.contains(file.list) || hunks.size() > kMaxGitHunks ||
        (!hunks.isEmpty() && file.fingerprint.size() != kDigestBytes)) {
        return {};
    }
    for (const auto value : hunks) {
        const auto fields = value.toArray();
        HunkAssignment hunk{fields[0].toString(), QByteArray::fromHex(fields[1].toString().toLatin1()),
                            fields[2].toInt(-1), fields[3].toInt(-1)};
        if (!names.contains(hunk.list) || hunk.id.size() != kDigestBytes || hunk.start < 0 || hunk.count < 0) {
            return {};
        }
        file.hunks.append(hunk);
    }
    return file;
}

}  // namespace

bool ChangeLists::canName(const QString& name, const QString& except) const {
    if (name.isEmpty() || name.size() > kMaxNameLength || name.contains(u'\n') || name.contains(u'\r')) {
        return false;
    }
    for (const auto& existing : names_) {
        if (existing != except && name.compare(existing, Qt::CaseInsensitive) == 0) {
            return false;
        }
    }
    return true;
}

bool ChangeLists::create(const QString& name) {
    const auto trimmed = name.trimmed();
    if (!canName(trimmed)) {
        return false;
    }
    names_.append(trimmed);
    return true;
}

bool ChangeLists::activate(const QString& name) {
    if (!names_.contains(name)) {
        return false;
    }
    active_ = name;
    return true;
}

bool ChangeLists::rename(const QString& name, const QString& replacement) {
    const auto trimmed = replacement.trimmed();
    const auto index = names_.indexOf(name);
    if (index < 0 || !canName(trimmed, name)) {
        return false;
    }
    names_[index] = trimmed;
    replaceList(name, trimmed);
    return true;
}

bool ChangeLists::remove(const QString& name, const QString& destination) {
    if (name == destination || !names_.contains(destination) || !names_.removeOne(name)) {
        return false;
    }
    replaceList(name, destination);
    return true;
}

void ChangeLists::replaceList(const QString& from, const QString& to) {
    if (active_ == from) {
        active_ = to;
    }
    for (auto& file : files_) {
        if (file.list == from) {
            file.list = to;
        }
        for (auto& hunk : file.hunks) {
            if (hunk.list == from) {
                hunk.list = to;
            }
        }
        collapse(file);
    }
}

bool ChangeLists::reconcile(const QList<GitFileStatus>& changes) {
    bool updated = false;
    QSet<QString> remaining;
    remaining.reserve(changes.size());
    for (const auto& change : changes) {
        remaining.insert(change.path);
        if (files_.contains(change.path)) {
            continue;
        }
        FileAssignment file = files_.value(change.originalPath, FileAssignment{active_, {}, {}});
        files_.insert(change.path, file);
        updated = true;
    }
    return files_.removeIf([&remaining](auto it) { return !remaining.contains(it.key()); }) > 0 || updated;
}

void ChangeLists::ensureFile(const QString& path) {
    if (!files_.contains(path)) {
        files_.insert(path, FileAssignment{active_, {}, {}});
    }
}

bool ChangeLists::moveFiles(const QStringList& paths, const QString& destination) {
    if (paths.isEmpty() || !names_.contains(destination)) {
        return false;
    }
    for (const auto& path : paths) {
        if (!files_.contains(path)) {
            return false;
        }
    }
    for (const auto& path : paths) {
        files_[path] = {destination, {}, {}};
    }
    return true;
}

bool ChangeLists::moveHunks(const GitPatch& patch, const QSet<int>& indexes, const QString& destination) {
    if (!names_.contains(destination) || !files_.contains(patch.path) || indexes.isEmpty()) {
        return false;
    }
    auto file = files_.value(patch.path);
    if (file.fingerprint != patch.fingerprint) {
        // 舊行號可能指向別人的修改。只有重新檢視過的差異可以建立新指派。
        // Old line numbers can identify someone else's changes. Rebuild only from a reviewed diff.
        file.fingerprint = patch.fingerprint;
        file.hunks.clear();
        for (const auto& hunk : patch.hunks) {
            file.hunks.append(assignment(hunk, file.list));
        }
    }
    for (const int index : indexes) {
        if (index < 0 || index >= file.hunks.size()) {
            return false;
        }
    }
    files_[patch.path] = file;
    return moveAssigned(patch.path, indexes, destination);
}

bool ChangeLists::moveAssigned(const QString& path, const QSet<int>& indexes, const QString& destination) {
    if (!names_.contains(destination) || indexes.isEmpty()) {
        return false;
    }
    auto file = files_.value(path);
    for (const int index : indexes) {
        if (index < 0 || index >= file.hunks.size()) {
            return false;
        }
        file.hunks[index].list = destination;
    }
    collapse(file);
    files_[path] = file;
    return true;
}

bool ChangeLists::afterCommit(const GitPatch& remaining, const QSet<int>& committed) {
    auto file = files_.value(remaining.path);
    if (file.hunks.size() != remaining.hunks.size() + committed.size() || committed.isEmpty()) {
        return false;
    }
    QList<HunkAssignment> kept;
    for (int index = 0; index < file.hunks.size(); ++index) {
        if (committed.contains(index)) {
            continue;
        }
        const auto& hunk = file.hunks.at(index);
        if (kept.size() >= remaining.hunks.size() || hunk.id != remaining.hunks.at(kept.size()).id) {
            return false;
        }
        kept.append(assignment(remaining.hunks.at(kept.size()), hunk.list));
    }
    file.hunks = kept;
    file.fingerprint = remaining.fingerprint;
    collapse(file);
    files_[remaining.path] = file;
    return true;
}

QByteArray ChangeLists::serialize() const {
    QJsonObject files;
    for (auto it = files_.cbegin(); it != files_.cend(); ++it) {
        const auto& file = it.value();
        QJsonObject object{{"list", file.list}};
        if (!file.hunks.isEmpty()) {
            QJsonArray hunks;
            for (const auto& hunk : file.hunks) {
                hunks.append(QJsonArray{hunk.list, QString::fromLatin1(hunk.id.toHex()), hunk.start, hunk.count});
            }
            object.insert("sha", QString::fromLatin1(file.fingerprint.toHex()));
            object.insert("hunks", hunks);
        }
        files.insert(it.key(), object);
    }
    const QJsonObject value{{"version", 1}, {"names", QJsonArray::fromStringList(names_)},
                            {"active", active_}, {"files", files}};
    return QJsonDocument(value).toJson(QJsonDocument::Compact);
}

ChangeLists ChangeLists::deserialize(const QByteArray& bytes) {
    const auto data = QJsonDocument::fromJson(bytes).object();
    if (data["version"].toInt() != 1) {
        return {};
    }
    ChangeLists model;
    model.names_.clear();
    const auto names = data["names"].toArray();
    for (const auto name : names) {
        if (!model.create(name.toString())) {
            return {};
        }
    }
    if (!model.activate(data["active"].toString())) {
        return {};
    }
    const auto files = data["files"].toObject();
    for (auto it = files.begin(); it != files.end(); ++it) {
        const auto file = readFile(it.value().toObject(), model.names_);
        if (!file.list.isEmpty()) {
            model.files_.insert(it.key(), file);
        }
    }
    return model;
}

}  // namespace je
