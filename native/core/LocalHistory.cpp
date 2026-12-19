#include "core/LocalHistory.h"

#include "core/LspTypes.h"
#include "core/TextEncodings.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QtEndian>

#include <algorithm>

namespace je {

namespace {

constexpr int kHashLength = 16;
constexpr char kSuffix[] = ".rev";
constexpr char kPathFile[] = "path.txt";

class HistoryQueue : public QThreadPool {
public:
    HistoryQueue() { setMaxThreadCount(1); }
};

QThreadPool* historyQueue() {
    static HistoryQueue queue;
    return &queue;
}

std::optional<QByteArray> readRevision(const HistoryRevision& revision) {
    constexpr qint64 kCompressedMargin = 128 * 1024;
    constexpr qint64 kLimit = LocalHistory::kMaxFileBytes + kCompressedMargin;
    QFile file(revision.storePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const QByteArray packed = file.read(kLimit + 1);
    if (packed.size() < 4 || packed.size() > kLimit) {
        return std::nullopt;
    }
    // qCompress 在檔頭記錄原始大小。先驗證長度，損壞的版本不得把現有檔案清空。
    // qCompress prefixes the original size. Reject broken revisions instead of clearing the current file.
    const quint32 length = qFromBigEndian<quint32>(packed.constData());
    if (length > LocalHistory::kMaxFileBytes || (length == 0 && packed.size() != 4)) {
        return std::nullopt;
    }
    const QByteArray text = qUncompress(packed);
    return text.size() == length ? std::make_optional(text) : std::nullopt;
}

std::optional<QString> normalizedText(const QByteArray& bytes) {
    auto text = decodeText(bytes, detectEncoding(bytes));
    if (text) {
        text->replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        text->replace(u'\r', u'\n');
    }
    return text;
}

std::optional<QByteArray> readCurrent(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > LocalHistory::kMaxFileBytes) {
        return std::nullopt;
    }
    const auto bytes = file.read(LocalHistory::kMaxFileBytes + 1);
    if (file.error() != QFile::NoError || bytes.size() != file.size() || bytes.size() > LocalHistory::kMaxFileBytes) {
        return std::nullopt;
    }
    return bytes;
}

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
    // 經由 QSaveFile 寫入，中途失敗也不會留下只寫一半的路徑檔。
    // Written through QSaveFile so a failed write never leaves a truncated path file behind.
    const QString pathFileName = QDir(folder).filePath(QLatin1StringView(kPathFile));
    if (!QFileInfo::exists(pathFileName)) {
        QSaveFile pathFile(pathFileName);
        if (pathFile.open(QIODevice::WriteOnly)) {
            pathFile.write(QFileInfo(filePath).absoluteFilePath().toUtf8());
            pathFile.commit();
        }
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
    return readRevision(revision).value_or(QByteArray{});
}

void LocalHistory::recordAsync(const QString& path, const QByteArray& bytes) const {
    if (bytes.size() > kMaxFileBytes) {
        return;
    }
    const auto captured = QDateTime::currentDateTimeUtc();
    (void)QtConcurrent::run(historyQueue(), [store = *this, path, bytes, captured]() mutable {
        store.record(path, bytes, {}, captured);
    });
}

void LocalHistory::pruneAsync() const {
    (void)QtConcurrent::run(historyQueue(), [store = *this]() mutable { store.prune(kDefaultDays, kDefaultMaxBytes); });
}

QFuture<QList<HistoryRevision>> LocalHistory::revisionsAsync(const QString& path) const {
    return QtConcurrent::run(historyQueue(), [store = *this, path] { return store.revisions(path); });
}

QFuture<HistoryTexts> LocalHistory::textsAsync(const HistoryRevision& revision, const QString& path,
                                              const std::optional<QString>& current) const {
    return QtConcurrent::run(historyQueue(), [revision, path, current] {
        const auto bytes = readRevision(revision);
        if (!bytes) {
            return HistoryTexts{};
        }
        const auto selected = normalizedText(*bytes);
        auto other = current;
        if (!other) {
            if (const auto disk = readCurrent(path)) {
                other = normalizedText(*disk);
            }
        }
        if (!selected || !other) {
            return HistoryTexts{};
        }
        return HistoryTexts{*selected, *other, true};
    });
}

QFuture<bool> LocalHistory::labelAsync(const QString& path, const std::optional<QString>& current, const QString& label) const {
    return QtConcurrent::run(historyQueue(), [store = *this, path, current, label]() mutable {
        const auto bytes = current ? std::make_optional(current->toUtf8()) : readCurrent(path);
        return bytes && store.record(path, *bytes, label);
    });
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
