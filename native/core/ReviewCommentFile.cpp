#include "core/ReviewCommentFile.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <limits>
#include <optional>

namespace je {

namespace {

constexpr char kFileName[] = "/comments.json";
constexpr qint64 kMaxFileBytes = 8LL * 1024 * 1024;

QJsonObject toJson(const ReviewComment& comment) {
    QJsonObject row{{"id", comment.id},
                    {"path", comment.path},
                    {"line", comment.line},
                    {"lines", comment.lines},
                    {"code", comment.code},
                    {"deletedLine", comment.deletedLine},
                    {"text", comment.text},
                    {"tree", comment.tree},
                    {"written", comment.written.toString(Qt::ISODate)},
                    {"handled", comment.handled},
                    {"note", comment.note},
                    {"source", comment.source}};
    if (!comment.replyRevision.isEmpty()) {
        row.insert(QStringLiteral("replyRevision"), comment.replyRevision);
    }
    return row;
}

bool validFields(const QJsonObject& object) {
    for (const char* key : {"code", "text", "tree", "written", "note", "source"}) {
        if (object.contains(key) && !object.value(key).isString()) {
            return false;
        }
    }
    for (const char* key : {"deletedLine", "handled"}) {
        if (object.contains(key) && !object.value(key).isBool()) {
            return false;
        }
    }
    if (object.contains("replyRevision") && QUuid::fromString(object.value("replyRevision").toString()).isNull()) {
        return false;
    }
    const int line = object.contains("line") ? object.value("line").toInt(-1) : 1;
    const int lines = object.contains("lines") ? object.value("lines").toInt(-1) : 1;
    return line >= 0 && lines > 0 && line <= std::numeric_limits<int>::max() - lines;
}

ReviewComment fromJson(const QJsonObject& object) {
    ReviewComment comment;
    comment.id = object.value("id").toInt();
    comment.path = object.value("path").toString();
    comment.line = std::max(1, object.value("line").toInt());
    comment.lines = std::max(1, object.value("lines").toInt(1));
    comment.code = object.value("code").toString();
    comment.deletedLine = object.value("deletedLine").toBool();
    comment.text = object.value("text").toString();
    comment.tree = object.value("tree").toString();
    comment.written = QDateTime::fromString(object.value("written").toString(), Qt::ISODate);
    comment.handled = object.value("handled").toBool();
    comment.note = object.value("note").toString();
    comment.source = object.value("source").toString();
    comment.replyRevision = object.value("replyRevision").toString();
    return comment;
}

ReviewCommentFile::Loaded parseComments(const QByteArray& json) {
    const auto document = QJsonDocument::fromJson(json);
    ReviewCommentFile::Loaded result;
    bool valid = document.isArray();
    bool hasCounter = false;
    QSet<int> ids;
    for (const QJsonValue& value : document.array()) {
        const auto object = value.toObject();
        if (object.size() == 1 && object.contains("lastIssuedId")) {
            const int last = object.value("lastIssuedId").toInt();
            valid = valid && !hasCounter && last > 0;
            hasCounter = true;
            result.lastId = std::max(result.lastId, last);
            continue;
        }
        const auto comment = fromJson(object);
        if (comment.id <= 0 || comment.path.isEmpty() || ids.contains(comment.id) || !validFields(object)) {
            valid = false;
            continue;
        }
        ids.insert(comment.id);
        result.lastId = std::max(result.lastId, comment.id);
        result.comments.append(comment);
    }
    if (!valid) {
        result.error = ReviewCommentFile::Error::Read;
    }
    return result;
}

// 缺檔代表首次使用。已存在的空檔案可能是中斷的寫入，不能當空清單覆蓋。
// A missing file is new. An existing empty file might be a partial write and must not be overwritten.
std::optional<QByteArray> readFile(const QString& path) {
    const QFileInfo info(path);
    if (info.isSymLink()) {
        return std::nullopt;
    }
    if (!info.exists()) {
        return QByteArray();
    }
    QFile file(path);
    if (!info.isFile() || info.size() > kMaxFileBytes || !file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    QByteArray bytes = file.read(kMaxFileBytes + 1);
    if (bytes.isEmpty() || bytes.size() > kMaxFileBytes || file.error() != QFileDevice::NoError || !file.atEnd()) {
        return std::nullopt;
    }
    return bytes;
}

QByteArray revision(const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

}  // namespace

QByteArray serializeReviewComments(const QList<ReviewComment>& comments, int lastId) {
    QJsonArray array;
    int highest = 0;
    for (const ReviewComment& comment : comments) {
        array.append(toJson(comment));
        highest = std::max(highest, comment.id);
    }
    // 最後一則被刪掉後也不能讓舊回覆指向新意見。舊版會忽略沒有路徑和編號的紀錄。
    // A late reply must never target a reused id. Older readers ignore entries without a path and id.
    if (lastId > highest) {
        array.append(QJsonObject{{"lastIssuedId", lastId}});
    }
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

QList<ReviewComment> readReviewComments(const QByteArray& json, int* lastId) {
    const auto result = parseComments(json);
    if (lastId) {
        *lastId = result.lastId;
    }
    return result.comments;
}

ReviewCommentFile::Loaded ReviewCommentFile::load(const CheckpointStore& store) {
    revision_.clear();
    const QString path = store.isValid() ? store.folder + QLatin1StringView(kFileName) : QString();
    const auto bytes = path.isEmpty() ? std::nullopt : readFile(path);
    if (!bytes) {
        return {{}, 0, Error::Read, path};
    }
    Loaded result = bytes->isEmpty() ? Loaded{} : parseComments(*bytes);
    if (result.error != Error::None) {
        return {{}, 0, Error::Read, path};
    }
    result.path = path;
    revision_ = revision(*bytes);
    return result;
}

ReviewCommentFile::Saved ReviewCommentFile::save(const CheckpointStore& store, const QList<ReviewComment>& comments, int lastId) {
    const QByteArray json = serializeReviewComments(comments, lastId);
    const auto error = json.size() > kMaxFileBytes ? Error::TooLarge : replace(store, json);
    return {error == Error::None ? QByteArray() : json, error};
}

ReviewCommentFile::Error ReviewCommentFile::replace(const CheckpointStore& store, const QByteArray& json) {
    if (!store.isValid() || revision_.isEmpty()) {
        return Error::Read;
    }
    const QString path = store.folder + QLatin1StringView(kFileName);
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock(0)) {
        return Error::Write;
    }
    const auto current = readFile(path);
    if (!current) {
        return Error::Write;
    }
    if (*current == json) {
        revision_ = revision(json);
        return Error::None;
    }
    if (revision(*current) != revision_) {
        return Error::Conflict;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size()) {
        return Error::Write;
    }
    // 外部編輯器不一定理會鎖，提交前再比一次 / An external editor may ignore our lock. Recheck just before committing.
    if (readFile(path) != current) {
        return Error::Conflict;
    }
    if (!file.commit()) {
        return Error::Write;
    }
    revision_ = revision(json);
    return Error::None;
}

QString ReviewCommentFile::message(Error error) {
    switch (error) {
        case Error::Read:
            return ReviewCommentStore::tr("Saved review comments could not be read. Check comments.json and retry.");
        case Error::Write:
            return ReviewCommentStore::tr("Review comments could not be saved. Copy the local version or retry.");
        case Error::Conflict:
            return ReviewCommentStore::tr("Review comments changed on disk. Copy the local version before reopening the project.");
        case Error::TooLarge:
            return ReviewCommentStore::tr("Review comments exceed 8 MiB. Copy the local version before removing comments.");
        case Error::None:
            return {};
    }
    return {};
}

}  // namespace je
