#include "core/WorktreeOverview.h"

#include "core/Review.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimeZone>

#include <algorithm>

namespace je {

namespace {

constexpr char kRecordFile[] = "/tests.json";
constexpr char kProgressFile[] = "/progress.json";
constexpr qsizetype kMaxNoteChars = 200;
constexpr qint64 kMaxRecordBytes = 64 * 1024;

bool writeJson(const QString& path, const QJsonObject& object) {
    QSaveFile file(path);
    const QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Compact);
    return file.open(QIODevice::WriteOnly) && file.write(json) == json.size() && file.commit();
}

QJsonObject readJson(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.size() <= kMaxRecordBytes ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QDateTime lastCommitTime(const CheckpointStore& store) {
    const GitOutput shown = runGitWorker(store.git, {QStringLiteral("log"), QStringLiteral("-1"), QStringLiteral("--format=%ct")});
    const qint64 seconds = shown.data.trimmed().toLongLong();
    return shown.ok && seconds > 0 ? QDateTime::fromSecsSinceEpoch(seconds, QTimeZone::UTC) : QDateTime();
}

/// 改過而還在的檔案裡最新的時間；刪掉的檔案看它的資料夾 / The newest time among changed files; for a deleted one, its folder's.
QDateTime newestFile(const CheckpointStore& store, const QList<TreeChange>& changes) {
    const QDir root(store.git.root);
    QDateTime newest;
    for (const TreeChange& change : changes) {
        QFileInfo file(root.filePath(change.path));
        if (!file.exists()) {
            file.setFile(file.path());
        }
        newest = std::max(newest, file.exists() ? file.lastModified(QTimeZone::UTC) : QDateTime());
    }
    return newest;
}

}  // namespace

bool saveTestRecord(const CheckpointStore& store, const TestRecord& record) {
    return writeJson(store.folder + QLatin1StringView(kRecordFile),
                     {{"title", record.title}, {"passed", record.passed}, {"failed", record.failed}, {"began", record.began.toMSecsSinceEpoch()}});
}

std::optional<TestRecord> readTestRecord(const CheckpointStore& store) {
    const QJsonObject json = readJson(store.folder + QLatin1StringView(kRecordFile));
    const qint64 began = json.value("began").toInteger();
    if (began <= 0) {
        return std::nullopt;
    }
    return TestRecord{json.value("title").toString(), json.value("passed").toInt(), json.value("failed").toInt(), QDateTime::fromMSecsSinceEpoch(began, QTimeZone::UTC)};
}

bool saveProgressNote(const CheckpointStore& store, const ProgressNote& note) {
    const QString path = store.folder + QLatin1StringView(kProgressFile);
    const QString text = note.text.simplified().left(kMaxNoteChars);
    if (text.isEmpty()) {
        return !QFile::exists(path) || QFile::remove(path);
    }
    return writeJson(path, {{"text", text}, {"ready", note.ready}, {"at", note.at.toMSecsSinceEpoch()}});
}

std::optional<ProgressNote> readProgressNote(const CheckpointStore& store) {
    const QJsonObject json = readJson(store.folder + QLatin1StringView(kProgressFile));
    const qint64 at = json.value("at").toInteger();
    if (at <= 0 || json.value("text").toString().isEmpty()) {
        return std::nullopt;
    }
    return ProgressNote{json.value("text").toString(), json.value("ready").toBool(), QDateTime::fromMSecsSinceEpoch(at, QTimeZone::UTC)};
}

WorktreeState readWorktreeState(const GitContext& git, const QString& checkpointsFolder, bool countOwn) {
    WorktreeState state;
    const CheckpointStore store = openCheckpointStore(git, checkpointsFolder, &state.error);
    if (!store.isValid()) {
        return state;
    }
    const Review review = readReview(store, {});
    state.error = review.error;
    state.tests = readTestRecord(store);
    state.progress = readProgressNote(store);
    if (review.to.isEmpty()) {
        return state;
    }
    for (const ReviewFile& file : review.files) {
        state.changes += static_cast<int>(file.hunks.size());
        state.unseen += static_cast<int>(std::count_if(file.hunks.cbegin(), file.hunks.cend(), [&review, countOwn](const ReviewHunk& hunk) { return !review.isSeen(hunk.id, countOwn); }));
    }
    // 看過但還沒提交的修改也是變動 / Changes that were seen but not committed yet are changes too.
    QString ignored;
    state.changed = std::max(lastCommitTime(store), newestFile(store, compareTrees(store, headTree(store), review.to, &ignored)));
    return state;
}

}  // namespace je
