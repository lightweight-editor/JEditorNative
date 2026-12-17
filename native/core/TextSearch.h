#pragma once

#include <QFutureWatcher>
#include <QHash>
#include <QList>
#include <QObject>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>
#include <optional>

namespace je {

struct SearchScope {
    QString directory;
    QString mask;
    bool commentsOnly = false;
    QHash<QString, QString> buffers = {};  // 依 pathKey 索引的未存檔內容 / Editor snapshots keyed by pathKey.
    bool captureVersions = false;
};

struct SearchOptions {
    QString text;
    bool caseSensitive = false;
    bool regex = false;
    bool wholeWord = false;
};

/// 一筆搜尋結果，行與欄從 0 起算，欄以 UTF-16 計 / One hit; line and column are 0-based, columns in UTF-16 units.
struct SearchHit {
    QString path;
    int line = 0;
    int column = 0;
    int length = 0;
    QString lineText;
    QByteArray diskVersion = {};
};

/// 依選項建立正規表示式；選項無效時回傳空值並寫入 error。
/// Build the regular expression for the options; nothing, with error set, when they are invalid.
std::optional<QRegularExpression> buildSearchPattern(const SearchOptions& options, QString* error);

/// 在一段文字裡找出所有符合處，最多 maxHits 筆 / Every match in a text, at most maxHits.
QList<SearchHit> searchInText(const QString& content, const QRegularExpression& pattern, int maxHits,
                              bool commentsOnly = false, const std::atomic_bool* cancel = nullptr);

/// 在背景搜尋一批檔案 / Searches a set of files on a worker thread.
class ProjectSearch : public QObject {
    Q_OBJECT

public:
    static constexpr int kMaxHits = 10000;
    static constexpr qint64 kMaxFileSize = 4 * 1024 * 1024;

    explicit ProjectSearch(QObject* parent = nullptr);
    ~ProjectSearch() override;

    /// 開始搜尋；路徑是 root 底下的相對路徑。之前的搜尋會被取消。
    /// Start a search over paths relative to root; a search still running is cancelled.
    void start(const QString& root, const QStringList& relativePaths, const QRegularExpression& pattern,
               const SearchScope& scope = {});
    void cancel();
    void setTaskTitle(const QString& title) { title_ = title; }

signals:
    void finished(const QList<je::SearchHit>& hits, bool truncated);
    void cancelled();

private:
    QString title_;
    std::shared_ptr<std::atomic_bool> cancel_;
    QFutureWatcher<QList<SearchHit>>* watcher_ = nullptr;
};

}  // namespace je
