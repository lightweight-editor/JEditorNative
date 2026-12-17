#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>

namespace je {

/// 一個本機歷史版本 / One Local History revision.
struct HistoryRevision {
    QString storePath;
    QDateTime time;
    QString label;
};

/// PyCharm 的 Local History：每次存檔或檔案在外面被改時記下一份壓縮的內容，和版本控制無關。
/// 每個檔案一個資料夾（路徑雜湊），每個版本一個檔，檔名帶時間與標籤，所以不需要索引檔。
/// PyCharm's Local History: a compressed copy of a file each time it is saved or changed elsewhere,
/// independent of version control. One folder per file (a hash of its path) and one file per
/// revision, with the time and label in the file name, so no index file is needed.
class LocalHistory {
public:
    /// PyCharm 預設保留 5 天 / PyCharm keeps 5 days by default.
    static constexpr int kDefaultDays = 5;
    static constexpr qint64 kDefaultMaxBytes = 200LL * 1024 * 1024;
    /// 太大的檔案不記，避免一次存檔寫出幾十 MB / Large files are skipped so a save never writes tens of MB.
    static constexpr qint64 kMaxFileBytes = 4LL * 1024 * 1024;

    explicit LocalHistory(QString storeDirectory);

    /// 記下一個版本；和最新的版本相同時不記。回傳是否寫了新版本。
    /// Record a revision, unless it equals the newest one. Returns whether a revision was written.
    bool record(const QString& filePath, const QByteArray& content, const QString& label = {},
                const QDateTime& time = QDateTime::currentDateTimeUtc());

    /// 某檔案的所有版本，新的在前 / A file's revisions, newest first.
    QList<HistoryRevision> revisions(const QString& filePath) const;
    QByteArray content(const HistoryRevision& revision) const;

    /// 刪掉超過天數的版本，再從最舊的刪到總大小不超過上限 / Drop revisions older than the age limit,
    /// then the oldest ones until the total fits the size limit.
    void prune(int maxDays, qint64 maxBytes, const QDateTime& now = QDateTime::currentDateTimeUtc());

    QString storeDirectory() const { return store_; }

private:
    QString folderFor(const QString& filePath) const;

    QString store_;
};

}  // namespace je
