#include "core/GitShelf.h"

#include "core/Settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>

namespace je {

namespace {

constexpr int kShelfFormat = 1;
constexpr int kMaxSlugLength = 40;
constexpr qint64 kMaxMetadataBytes = 1024 * 1024;
// 和 runGitWorker 的輸出上限一致，git diff 產生不了更大的修補檔。
// Matches runGitWorker's output limit: git diff cannot produce a larger patch through it.
constexpr int kMaxShelfPatchBytes = 16 * 1024 * 1024;
constexpr char kDiffHeader[] = "diff --git ";
constexpr int kOctalDigits = 3;
constexpr int kOctalBase = 8;

QByteArray nulJoined(const QStringList& paths) {
    QByteArray bytes;
    for (const QString& path : paths) {
        bytes.append(path.toUtf8()).append('\0');
    }
    return bytes;
}

// git 以 C 語言字串格式引用特殊路徑 / git quotes unusual paths as C strings.
QByteArray unquote(const QByteArray& text) {
    QByteArray result;
    qsizetype pos = 1;
    while (pos < text.size() && text.at(pos) != '"') {
        char c = text.at(pos++);
        if (c == '\\' && pos < text.size()) {
            const char escape = text.at(pos++);
            if (escape >= '0' && escape <= '7' && pos + kOctalDigits - 1 <= text.size()) {
                c = static_cast<char>(text.mid(pos - 1, kOctalDigits).toInt(nullptr, kOctalBase));
                pos += kOctalDigits - 1;
            } else {
                c = escape == 'n' ? '\n' : escape == 't' ? '\t' : escape;
            }
        }
        result.append(c);
    }
    return result;
}

// "a/P b/P" 或引號形式；--no-renames 讓兩邊相同，所以取 a/ 之後的一半。
// "a/P b/P" or the quoted form; --no-renames makes both sides equal, so take the half after a/.
QString headerPath(const QByteArray& line) {
    const QByteArray rest = line.mid(qsizetype(sizeof(kDiffHeader)) - 1);
    if (rest.startsWith('"')) {
        const QByteArray path = unquote(rest);
        return path.startsWith("a/") ? QString::fromUtf8(path.mid(2)) : QString();
    }
    constexpr qsizetype kPrefixes = 5;  // "a/" + " " + "b/"
    if (!rest.startsWith("a/") || rest.size() < kPrefixes || (rest.size() - kPrefixes) % 2 != 0) {
        return {};
    }
    const qsizetype length = (rest.size() - kPrefixes) / 2;
    return QString::fromUtf8(rest.mid(2, length));
}

struct PatchPart {
    QString path;
    QByteArray bytes;
};

QList<PatchPart> splitPatch(const QByteArray& patch) {
    QList<PatchPart> parts;
    qsizetype pos = 0;
    while (pos < patch.size()) {
        const qsizetype lineEnd = patch.indexOf('\n', pos);
        const qsizetype next = lineEnd < 0 ? patch.size() : lineEnd + 1;
        if (patch.mid(pos, next - pos).startsWith(kDiffHeader)) {
            const QByteArray line = patch.mid(pos, (lineEnd < 0 ? patch.size() : lineEnd) - pos);
            parts.append(PatchPart{headerPath(line), {}});
        }
        if (!parts.isEmpty()) {
            parts.last().bytes += patch.mid(pos, next - pos);
        }
        pos = next;
    }
    return parts;
}

// 檔案狀態必須和使用者選的時候一致，否則重新檢視 / The files must still look as they did when chosen.
QString validateShelve(const GitContext& context, const ShelveRequest& request, QStringList* paths) {
    if (request.head.isEmpty()) {
        return QCoreApplication::translate("GitShelf", "Shelving needs at least one commit.");
    }
    const auto snapshot = readGitSnapshot(context);
    if (!snapshot.error.isEmpty()) {
        return snapshot.error;
    }
    const QString stale = QCoreApplication::translate("GitShelf", "Changes have moved. Review the selection again.");
    if (snapshot.status.headOid != request.head || request.files.isEmpty()) {
        return stale;
    }
    QHash<QString, GitFileStatus> live;
    for (const auto& file : snapshot.status.files) {
        live.insert(file.path, file);
    }
    for (const auto& file : request.files) {
        const auto found = live.value(file.path);
        if (found.path != file.path || found.originalPath != file.originalPath || found.index != file.index ||
            found.worktree != file.worktree || found.untracked || found.conflicted) {
            return stale;
        }
        if (!file.originalPath.isEmpty()) {
            paths->append(file.originalPath);
        }
        paths->append(file.path);
    }
    return {};
}

bool saveShelf(const ShelfEntry& entry, const QByteArray& patch) {
    if (!QDir().mkpath(entry.folder)) {
        return false;
    }
    QSaveFile file(QDir(entry.folder).filePath(QLatin1StringView(kShelfPatchFile)));
    return file.open(QIODevice::WriteOnly) && file.write(patch) == patch.size() && file.commit() &&
           writeShelfMetadata(entry);
}

std::optional<ShelfEntry> readShelf(const QString& folder) {
    QFile file(QDir(folder).filePath(QLatin1StringView(kShelfMetadataFile)));
    if (!QFileInfo::exists(QDir(folder).filePath(QLatin1StringView(kShelfPatchFile))) || !file.open(QIODevice::ReadOnly) ||
        file.size() > kMaxMetadataBytes) {
        return std::nullopt;
    }
    return parseShelf(file.readAll(), folder);
}

}  // namespace

QString shelfDirectory(const QString& configDirectory, const QString& repositoryRoot) {
    return QDir(configDirectory).filePath(QStringLiteral("shelf/") + projectGroup(repositoryRoot));
}

QString shelfFolderName(const QString& name, const QDateTime& created) {
    QString slug;
    for (const QChar c : name.trimmed()) {
        const bool safe = (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || (c >= u'0' && c <= u'9') || c == u'-';
        if (safe) {
            slug.append(c);
        } else if (!slug.endsWith(u'_')) {
            slug.append(u'_');
        }
        if (slug.size() >= kMaxSlugLength) {
            break;
        }
    }
    if (slug.isEmpty() || slug == QStringLiteral("_")) {
        slug = QStringLiteral("shelf");
    }
    return created.toUTC().toString(QStringLiteral("yyyyMMdd-HHmmsszzz")) + u'-' + slug;
}

QByteArray serializeShelf(const ShelfEntry& entry) {
    QJsonObject object;
    object.insert(QStringLiteral("format"), kShelfFormat);
    object.insert(QStringLiteral("name"), entry.name);
    object.insert(QStringLiteral("created"), entry.created.toUTC().toString(Qt::ISODateWithMs));
    object.insert(QStringLiteral("files"), QJsonArray::fromStringList(entry.files));
    return QJsonDocument(object).toJson(QJsonDocument::Indented);
}

std::optional<ShelfEntry> parseShelf(const QByteArray& json, const QString& folder) {
    const QJsonDocument document = QJsonDocument::fromJson(json);
    const QJsonObject object = document.object();
    if (!document.isObject() || object.value(QStringLiteral("format")).toInt() != kShelfFormat) {
        return std::nullopt;
    }
    ShelfEntry entry;
    entry.folder = folder;
    entry.name = object.value(QStringLiteral("name")).toString();
    entry.created = QDateTime::fromString(object.value(QStringLiteral("created")).toString(), Qt::ISODateWithMs);
    const QJsonValue files = object.value(QStringLiteral("files"));
    if (entry.name.isEmpty() || !entry.created.isValid() || !files.isArray()) {
        return std::nullopt;
    }
    entry.created = entry.created.toUTC();
    for (const QJsonValue& file : files.toArray()) {
        if (!file.isString()) {
            return std::nullopt;
        }
        entry.files.append(file.toString());
    }
    return entry;
}

QList<ShelfEntry> listShelves(const QString& directory) {
    QList<ShelfEntry> result;
    if (directory.isEmpty()) {
        return result;
    }
    for (const QFileInfo& folder : QDir(directory).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (auto entry = readShelf(folder.absoluteFilePath())) {
            result.append(std::move(*entry));
        }
    }
    std::sort(result.begin(), result.end(), [](const ShelfEntry& a, const ShelfEntry& b) {
        return a.created != b.created ? a.created > b.created : a.folder > b.folder;
    });
    return result;
}

bool writeShelfMetadata(const ShelfEntry& entry) {
    QSaveFile file(QDir(entry.folder).filePath(QLatin1StringView(kShelfMetadataFile)));
    const QByteArray bytes = serializeShelf(entry);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

std::optional<QByteArray> readShelfPatch(const ShelfEntry& entry) {
    QFile file(QDir(entry.folder).filePath(QLatin1StringView(kShelfPatchFile)));
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxShelfPatchBytes) {
        return std::nullopt;
    }
    QByteArray bytes = file.readAll();
    return file.error() == QFile::NoError ? std::make_optional(std::move(bytes)) : std::nullopt;
}

bool deleteShelf(const ShelfEntry& entry) {
    // 只刪真的是擱置的資料夾，路徑錯了也不會清掉別的東西。
    // Only remove a folder that really is a shelf, so a wrong path never clears anything else.
    if (entry.folder.isEmpty() || !QFileInfo::exists(QDir(entry.folder).filePath(QLatin1StringView(kShelfMetadataFile)))) {
        return false;
    }
    return QDir(entry.folder).removeRecursively();
}

QStringList patchFilePaths(const QByteArray& patch) {
    QStringList paths;
    for (const auto& part : splitPatch(patch)) {
        if (!part.path.isEmpty() && !paths.contains(part.path)) {
            paths.append(part.path);
        }
    }
    return paths;
}

QByteArray patchSection(const QByteArray& patch, const QString& path) {
    QByteArray result;
    for (const auto& part : splitPatch(patch)) {
        if (part.path == path) {
            result += part.bytes;
        }
    }
    return result;
}

ShelveResult shelveChanges(const GitContext& context, const ShelveRequest& request) {
    QStringList paths;
    if (const QString error = validateShelve(context, request, &paths); !error.isEmpty()) {
        return {false, error, {}};
    }
    // 固定前綴並關掉外部工具，使用者的 git 設定不會讓修補檔無法套用；--binary 連二進位檔一起存。
    // Fixed prefixes and no external tools so user settings cannot break the patch; --binary keeps binary files.
    const QStringList diff{"--literal-pathspecs", "-c", "core.quotepath=false", "diff", "--binary", "--no-color",
                           "--no-ext-diff", "--no-textconv", "--no-renames", "--src-prefix=a/", "--dst-prefix=b/",
                           "HEAD", "--"};
    const auto patch = runGitWorker(context, diff + paths, {}, kMaxShelfPatchBytes);
    if (!patch.ok) {
        return {false, patch.error, {}};
    }
    if (patch.data.isEmpty()) {
        return {false, QCoreApplication::translate("GitShelf", "There are no changes to shelve."), {}};
    }
    // 修補檔必須能把工作目錄還原回來，才可以丟掉這些變更。
    // The patch must be able to rebuild the working tree before the changes may be dropped.
    const auto check = runGitWorker(context, {"apply", "--check", "--reverse", "--whitespace=nowarn"}, patch.data);
    if (!check.ok) {
        return {false, QCoreApplication::translate("GitShelf", "The changes could not be saved as a patch: %1").arg(check.error), {}};
    }
    const ShelfEntry entry{QDir(request.directory).filePath(shelfFolderName(request.name, request.created)),
                           request.name, request.created.toUTC(), patchFilePaths(patch.data)};
    if (!saveShelf(entry, patch.data)) {
        QDir(entry.folder).removeRecursively();
        return {false, QCoreApplication::translate("GitShelf", "Could not write the shelf to %1").arg(entry.folder), {}};
    }
    // HEAD 裡沒有的新檔也會被刪掉，內容已在擱置裡 / New files absent from HEAD are removed too; the shelf holds them.
    const QStringList restore{"--literal-pathspecs", "restore", "--staged", "--worktree", "--source=HEAD",
                              "--pathspec-from-file=-", "--pathspec-file-nul"};
    const auto reverted = runGitWorker(context, restore, nulJoined(paths));
    // 擱置已存好；還原失敗時保留它，變更不會遺失 / The shelf is saved; keep it when the revert fails so nothing is lost.
    return {reverted.ok, reverted.error, entry};
}

UnshelveResult unshelveChanges(const GitContext& context, const ShelfEntry& entry, bool removeApplied) {
    const auto patch = readShelfPatch(entry);
    if (!patch || patch->isEmpty()) {
        return {false, false, false, QCoreApplication::translate("GitShelf", "Could not read the shelf.")};
    }
    UnshelveResult result;
    // 直接套用不動索引；工作目錄已改過時才用 --3way，它會更新索引並留下衝突標記。
    // A direct apply leaves the index alone; --3way, only when the tree moved on, updates it and leaves conflict markers.
    const auto direct = runGitWorker(context, {"apply", "--whitespace=nowarn"}, *patch);
    if (direct.ok) {
        result.ok = result.clean = true;
    } else {
        const auto merged = runGitWorker(context, {"apply", "--3way", "--whitespace=nowarn"}, *patch);
        result.output = merged.ok ? QString() : merged.error;
        result.ok = result.clean = merged.ok;
        if (!merged.ok) {
            const auto snapshot = readGitSnapshot(context);
            result.ok = std::any_of(snapshot.status.files.cbegin(), snapshot.status.files.cend(), [&entry](const GitFileStatus& file) {
                return file.conflicted && entry.files.contains(file.path);
            });
        }
    }
    if (result.clean && removeApplied) {
        result.removed = deleteShelf(entry);
    }
    return result;
}

}  // namespace je
