#include "core/LocalHistory.h"

#include "core/LspTypes.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <algorithm>

namespace je {

namespace {

constexpr int kHashLength = 16;
constexpr char kSuffix[] = ".rev";
constexpr char kPathFile[] = "path.txt";

QString encodeLabel(const QString& label) {
    return QString::fromLatin1(label.toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QString decodeLabel(const QString& encoded) {
    return QString::fromUtf8(QByteArray::fromBase64(encoded.toLatin1(), QByteArray::Base64UrlEncoding));
}

// 檔名：<UTC 毫秒>[-<標籤 base64url>].rev / File name: <UTC milliseconds>[-<label base64url>].rev
HistoryRevision parseName(const QFileInfo& file) {
    const QString base = file.completeBaseName();
    const qsizetype dash = base.indexOf(u'-');
    HistoryRevision revision;
    revision.storePath = file.absoluteFilePath();
    revision.time = QDateTime::fromMSecsSinceEpoch(base.left(dash < 0 ? base.size() : dash).toLongLong(), QTimeZone::UTC);
    revision.label = dash < 0 ? QString() : decodeLabel(base.mid(dash + 1));
    return revision;
}

}  // namespace

LocalHistory::LocalHistory(QString storeDirectory) : store_(std::move(storeDirectory)) {}

QString LocalHistory::folderFor(const QString& filePath) const {
    const QByteArray digest = QCryptographicHash::hash(pathKey(filePath).toUtf8(), QCryptographicHash::Sha1);
    return QDir(store_).filePath(QString::fromLatin1(digest.toHex().left(kHashLength)));
}

bool LocalHistory::record(const QString& filePath, const QByteArray& content, const QString& label, const QDateTime& time) {
    if (content.size() > kMaxFileBytes) {
        return false;
    }
    const QList<HistoryRevision> existing = revisions(filePath);
    if (!existing.isEmpty() && label.isEmpty() && this->content(existing.first()) == content) {
        return false;
    }
    const QString folder = folderFor(filePath);
    QDir().mkpath(folder);
    QFile pathFile(QDir(folder).filePath(QLatin1StringView(kPathFile)));
    if (!pathFile.exists() && pathFile.open(QIODevice::WriteOnly)) {
        pathFile.write(QFileInfo(filePath).absoluteFilePath().toUtf8());
        pathFile.close();
    }
    // 同一毫秒裡的第二個版本往後挪一毫秒，檔名才不會撞 / A second revision in the same millisecond moves on by one.
    qint64 stamp = time.toMSecsSinceEpoch();
    if (!existing.isEmpty()) {
        stamp = std::max(stamp, existing.first().time.toMSecsSinceEpoch() + 1);
    }
    QString name = QString::number(stamp);
    if (!label.isEmpty()) {
        name += u'-' + encodeLabel(label);
    }
    QSaveFile file(QDir(folder).filePath(name + QLatin1StringView(kSuffix)));
    const QByteArray packed = qCompress(content);
    return file.open(QIODevice::WriteOnly) && file.write(packed) == packed.size() && file.commit();
}

QList<HistoryRevision> LocalHistory::revisions(const QString& filePath) const {
    QList<HistoryRevision> result;
    const QDir folder(folderFor(filePath));
    for (const QFileInfo& file : folder.entryInfoList({QStringLiteral("*") + QLatin1StringView(kSuffix)}, QDir::Files)) {
        result.append(parseName(file));
    }
    std::sort(result.begin(), result.end(), [](const HistoryRevision& a, const HistoryRevision& b) { return a.time > b.time; });
    return result;
}

QByteArray LocalHistory::content(const HistoryRevision& revision) const {
    QFile file(revision.storePath);
    return file.open(QIODevice::ReadOnly) ? qUncompress(file.readAll()) : QByteArray();
}

void LocalHistory::prune(int maxDays, qint64 maxBytes, const QDateTime& now) {
    const QDateTime oldest = now.addDays(-maxDays);
    QList<QFileInfo> kept;
    const QDir store(store_);
    for (const QFileInfo& folder : store.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        for (const QFileInfo& file : QDir(folder.absoluteFilePath()).entryInfoList({QStringLiteral("*") + QLatin1StringView(kSuffix)}, QDir::Files)) {
            if (parseName(file).time < oldest) {
                QFile::remove(file.absoluteFilePath());
            } else {
                kept.append(file);
            }
        }
    }
    qint64 total = 0;
    for (const QFileInfo& file : kept) {
        total += file.size();
    }
    std::sort(kept.begin(), kept.end(), [](const QFileInfo& a, const QFileInfo& b) { return parseName(a).time < parseName(b).time; });
    for (const QFileInfo& file : kept) {
        if (total <= maxBytes) {
            break;
        }
        total -= file.size();
        QFile::remove(file.absoluteFilePath());
    }
}

}  // namespace je
