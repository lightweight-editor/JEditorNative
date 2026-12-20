#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QFuture>
#include <QList>
#include <optional>
#include <QString>

namespace je {

/// 一個本機歷史版本 / One Local History revision.
struct HistoryRevision {
    QString storePath;
    QDateTime time;
    QString label;
};

struct HistoryTexts {
    QString selected;
    QString current;
    bool valid = false;
};

/// 最近變更的一筆：某檔案的一個版本與它前一個版本（沒有時為空）。
/// One recent change: a revision of a file and the revision before it (empty when there is none).
struct HistoryEvent {
    QString filePath;
    HistoryRevision revision;
    QString previousStorePath;
};

/// PyCharm 的 Recent Changes 一列：幾乎同時存下的檔案（例如 Save All），或一個有標籤的版本。
/// A row of PyCharm's Recent Changes: files saved at nearly the same moment (Save All, say) or one labeled revision.
struct HistoryChangeSet {
    QDateTime time;  ///< 最新一筆的時間 / The time of its newest event.
    QString label;
    QList<HistoryEvent> events;
};

/// 一筆變更前後的內容 / The content before and after one change.
struct HistoryChangeTexts {
    QString filePath;
    QString before;
    QString after;
    bool hasBefore = false;
    bool valid = false;
};

/// 依時間分組，新的在前：相隔不超過 gapMs 的事件歸成一組；有標籤的版本或同一檔案再出現時另起一組。
/// Group events newest first: events at most gapMs apart share a set; a labeled revision, or the same
/// file again, starts a new one. At most maxSets sets are returned.
QList<HistoryChangeSet> groupHistoryEvents(QList<HistoryEvent> events, qint64 gapMs, int maxSets);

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

    /// 同一個背景佇列依序處理存檔、讀取與清理，確保顯示清單時可見剛儲存的版本。
    /// Serialize writes, reads and pruning on a worker so the list includes the most recent save.
    void recordAsync(const QString& path, const QByteArray& bytes) const;
    void pruneAsync() const;
    QFuture<QList<HistoryRevision>> revisionsAsync(const QString& path) const;
    QFuture<HistoryTexts> textsAsync(const HistoryRevision& revision, const QString& path,
                                      const std::optional<QString>& current) const;
    QFuture<bool> labelAsync(const QString& path, const std::optional<QString>& current, const QString& label) const;

    /// 一起存的檔案通常相隔不到幾秒 / Files saved together are seldom more than a few seconds apart.
    static constexpr qint64 kChangeGapMs = 3000;
    static constexpr int kMaxRecentEvents = 2000;
    static constexpr int kMaxChangeSets = 200;

    /// 專案底下所有檔案的變更，新的在前，最多 limit 筆；檔案的第一個版本不算變更（除非有標籤）。
    /// The changes of every file under the project, newest first, at most limit of them. A file's first
    /// revision is not a change unless it carries a label.
    QList<HistoryEvent> projectEvents(const QString& projectRoot, int limit) const;
    QFuture<QList<HistoryChangeSet>> recentChangesAsync(const QString& projectRoot) const;
    QFuture<QList<HistoryChangeTexts>> changeTextsAsync(const QList<HistoryEvent>& events) const;

    QString storeDirectory() const { return store_; }

private:
    QString folderFor(const QString& filePath) const;

    QString store_;
};

}  // namespace je
