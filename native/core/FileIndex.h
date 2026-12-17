#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>

namespace je {

/// 掃描時略過的資料夾（版本控制、虛擬環境、快取、建置輸出）。
/// Folders skipped while scanning: version control, virtual environments, caches, build output.
bool isIgnoredDirectory(const QString& name);

/// 列出專案裡的檔案（相對路徑，以 / 分隔），最多 limit 個；cancel 為真時提早結束。
/// excluded 是使用者標成排除的資料夾（相對路徑），整棵略過，像 PyCharm 的 Mark Directory as Excluded。
/// List the project's files as '/'-separated relative paths, at most limit; stops early once cancel is
/// set. excluded holds the folders the user marked as excluded (relative paths), skipped as a whole, as
/// PyCharm's Mark Directory as Excluded does.
QStringList scanProjectFiles(const QString& root, int limit, const std::atomic_bool* cancel = nullptr,
                             const QStringList& excluded = {});

/// 在背景執行緒建立並保存專案的檔案清單。
/// Builds and keeps the project's file list on a worker thread.
class FileIndex : public QObject {
    Q_OBJECT

public:
    static constexpr int kFileLimit = 200000;

    explicit FileIndex(QObject* parent = nullptr);
    ~FileIndex() override;

    /// 重新掃描 root；之前的掃描會被取消 / Rescan root; a scan still running is cancelled.
    void rebuild(const QString& root, const QStringList& excluded = {});

    quint64 generation() const { return generation_; }
    QString root() const { return root_; }
    const QStringList& excluded() const { return excluded_; }
    const QStringList& files() const { return files_; }
    bool isReady() const { return ready_; }
    bool isIndexing() const { return watcher_ != nullptr; }

signals:
    void projectChanged();
    void rebuilding();
    void cancelled();
    void ready();

private:
    void cancelRunning();

    quint64 generation_ = 0;
    QString root_;
    QStringList excluded_;
    QStringList files_;
    bool ready_ = false;
    std::shared_ptr<std::atomic_bool> cancel_;
    QFutureWatcher<QStringList>* watcher_ = nullptr;
};

}  // namespace je
