#include "core/ProjectFileChange.h"

#include "core/LspTypes.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace je {
namespace {

using Kind = ProjectFileChange::Kind;
using Outcome = ProjectFileResult::Outcome;

constexpr qsizetype kChunkBytes = 64 * 1024;

bool validName(const QString& name, bool allowSubfolders) {
    const auto relative = QDir::fromNativeSeparators(name);
    if (QDir::isAbsolutePath(relative) || relative.contains(QChar::Null)
        || (!allowSubfolders && relative.contains(u'/'))) {
        return false;
    }
    const auto parts = relative.split(u'/');
    for (const auto& part : parts) {
        if (part.isEmpty() || part == "." || part == "..") {
            return false;
        }
#ifdef Q_OS_WIN
        if (part.contains(u':') || part.endsWith(u' ') || part.endsWith(u'.')) {
            return false;
        }
#endif
    }
    return true;
}

bool safePath(const ProjectLayout& project, const QString& path) {
    if (path.isEmpty() || QDir::isRelativePath(path) || !project.inPrimaryRoot(path)) {
        return false;
    }
    // 檢查目標本身與每一層父目錄，包含尚未建立的檔案上方的連結。
    // A nonexistent destination can still be reached through a linked ancestor.
    auto current = QDir::cleanPath(path);
    const auto root = pathKey(project.root());
    for (;;) {
        const QFileInfo info(current);
        if (info.isSymLink() || info.isJunction() || info.isShortcut()) {
            return false;
        }
        if (pathKey(current) == root) {
            return true;
        }
        const auto parent = info.absolutePath();
        if (parent == current) {
            return false;
        }
        current = parent;
    }
}

ProjectFileResult createOrRename(const ProjectLayout& project, const ProjectFileChange& change,
                                 const std::atomic_bool& cancel) {
    const bool rename = change.kind == Kind::Rename;
    if (!validName(change.name, !rename)) {
        return {Outcome::UnsafePath};
    }
    const auto parent = rename ? QFileInfo(change.path).absolutePath() : change.path;
    const auto target = QDir::cleanPath(QDir(parent).filePath(change.name));
    if (!safePath(project, target)) {
        return {Outcome::UnsafePath};
    }
    if (QFileInfo::exists(target)) {
        return {Outcome::AlreadyExists};
    }
    if (cancel.load()) {
        return {Outcome::Cancelled};
    }
    if (rename) {
        return {QDir().rename(change.path, target) ? Outcome::Applied : Outcome::Failed, target};
    }
    if (change.kind == Kind::NewDirectory) {
        return {QDir().mkpath(target) ? Outcome::Applied : Outcome::Failed, target};
    }
    if (!QDir().mkpath(QFileInfo(target).absolutePath()) || !safePath(project, target)) {
        return {Outcome::Failed};
    }
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(change.content) != change.content.size()) {
        return {Outcome::Failed, {}, file.errorString()};
    }
    if (cancel.load()) {
        return {Outcome::Cancelled};
    }
    if (QFileInfo::exists(target) || !safePath(project, target)) {
        return {Outcome::Changed};
    }
    return file.commit() ? ProjectFileResult{Outcome::Applied, target}
                         : ProjectFileResult{Outcome::Failed, {}, file.errorString()};
}

QString ignoreEntry(const QDir& root, const QString& path) {
    // 使用者只選取一個路徑，方括號和星號等字元不可變成忽略萬用字元。
    // Quote Git glob metacharacters so the rule only matches the chosen path.
    QString entry = QStringLiteral("/");
    const auto relative = root.relativeFilePath(path);
    for (const auto c : relative) {
        if (c == u'\r' || c == u'\n') {
            return {};
        }
        if (c == u'[' || c == u']' || c == u'*' || c == u'?' || c == u'\\') {
            entry += u'\\';
        }
        entry += c;
    }
    if (QFileInfo(path).isDir()) {
        entry += u'/';
    }
    return entry;
}

ProjectFileResult appendIgnore(const ProjectLayout& project, const QString& path, const std::atomic_bool& cancel) {
    const QDir root(project.root());
    const auto target = root.filePath(QStringLiteral(".gitignore"));
    const auto entry = ignoreEntry(root, path);
    if (entry.isEmpty() || !safePath(project, target)) {
        return {Outcome::UnsafePath};
    }
    const QFileInfo before(target);
    const auto previousSize = before.size();
    const auto previousTime = before.lastModified();
    QFile existing(target);
    if (before.exists() && (!before.isFile() || !existing.open(QIODevice::ReadOnly))) {
        return {Outcome::Failed, {}, existing.errorString()};
    }
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly)) {
        return {Outcome::Failed, {}, file.errorString()};
    }
    QByteArray newline;
    char last = '\n';
    while (existing.isOpen() && !existing.atEnd()) {
        if (cancel.load()) {
            return {Outcome::Cancelled};
        }
        const auto bytes = existing.read(kChunkBytes);
        if (bytes.isEmpty() || existing.error() != QFile::NoError) {
            return {Outcome::Failed, {}, existing.errorString()};
        }
        if (file.write(bytes) != bytes.size()) {
            return {Outcome::Failed, {}, file.errorString()};
        }
        const auto lf = newline.isEmpty() ? bytes.indexOf('\n') : -1;
        if (lf >= 0) {
            newline = (lf == 0 ? last : bytes.at(lf - 1)) == '\r' ? "\r\n" : "\n";
        }
        last = bytes.back();
    }
    existing.close();
    if (newline.isEmpty()) {
        newline = "\n";
    }
    const auto addition = (last == '\n' ? QByteArray() : newline) + entry.toUtf8() + newline;
    const QFileInfo current(target);
    if (!safePath(project, target) || current.exists() != before.exists() || current.size() != previousSize
        || current.lastModified() != previousTime) {
        return {Outcome::Changed};
    }
    if (cancel.load()) {
        return {Outcome::Cancelled};
    }
    if (file.write(addition) != addition.size() || !file.commit()) {
        return {Outcome::Failed, {}, file.errorString()};
    }
    return {Outcome::Applied, target, entry};
}

}  // namespace

ProjectFileResult changeProjectFile(const ProjectLayout& project, const ProjectFileChange& change,
                                    const std::atomic_bool& cancel) {
    if (cancel.load()) {
        return {Outcome::Cancelled};
    }
    const bool create = change.kind == Kind::NewFile || change.kind == Kind::NewDirectory;
    if (!safePath(project, change.path) || (!create && pathKey(change.path) == pathKey(project.root()))) {
        return {Outcome::UnsafePath};
    }
    const QFileInfo selected(change.path);
    if (!selected.exists() || (create && !selected.isDir())
        || (change.expectedModified.isValid() && selected.lastModified() != change.expectedModified)) {
        return {Outcome::Changed};
    }
    switch (change.kind) {
    case Kind::NewFile:
    case Kind::NewDirectory:
    case Kind::Rename:
        return createOrRename(project, change, cancel);
    case Kind::Ignore:
        return appendIgnore(project, change.path, cancel);
    case Kind::Trash:
        if (cancel.load()) {
            return {Outcome::Cancelled};
        }
        return {QFile::moveToTrash(change.path) ? Outcome::Applied : Outcome::Failed, change.path};
    }
    Q_UNREACHABLE();
}

}  // namespace je
