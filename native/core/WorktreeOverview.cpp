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
constexpr qint64 kMaxRecordBytes = 64 * 1024;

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
    QSaveFile file(store.folder + QLatin1StringView(kRecordFile));
    const QByteArray json = QJsonDocument(QJsonObject{{"title", record.title}, {"passed", record.passed}, {"failed", record.failed},
                                                      {"began", record.began.toMSecsSinceEpoch()}}).toJson(QJsonDocument::Compact);
    return file.open(QIODevice::WriteOnly) && file.write(json) == json.size() && file.commit();
}

std::optional<TestRecord> readTestRecord(const CheckpointStore& store) {
    QFile file(store.folder + QLatin1StringView(kRecordFile));
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxRecordBytes) {
        return std::nullopt;
    }
    const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    const qint64 began = json.value("began").toInteger();
    if (began <= 0) {
        return std::nullopt;
    }
    return TestRecord{json.value("title").toString(), json.value("passed").toInt(), json.value("failed").toInt(), QDateTime::fromMSecsSinceEpoch(began, QTimeZone::UTC)};
}

WorktreeState readWorktreeState(const GitContext& git, const QString& checkpointsFolder) {
    WorktreeState state;
    const CheckpointStore store = openCheckpointStore(git, checkpointsFolder, &state.error);
    if (!store.isValid()) {
        return state;
    }
    const Review review = readReview(store, {});
    state.error = review.error;
    state.tests = readTestRecord(store);
    if (review.to.isEmpty()) {
        return state;
    }
    for (const ReviewFile& file : review.files) {
        state.changes += static_cast<int>(file.hunks.size());
        state.unseen += static_cast<int>(std::count_if(file.hunks.cbegin(), file.hunks.cend(), [&review](const ReviewHunk& hunk) { return !review.seen.contains(hunk.id); }));
    }
    // 看過但還沒提交的修改也是變動 / Changes that were seen but not committed yet are changes too.
    QString ignored;
    state.changed = std::max(lastCommitTime(store), newestFile(store, compareTrees(store, headTree(store), review.to, &ignored)));
    return state;
}

}  // namespace je
