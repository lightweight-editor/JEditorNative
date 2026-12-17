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
/// List the project's files as '/'-separated relative paths, at most limit; stops early once cancel is set.
QStringList scanProjectFiles(const QString& root, int limit, const std::atomic_bool* cancel = nullptr);

/// 在背景執行緒建立並保存專案的檔案清單。
/// Builds and keeps the project's file list on a worker thread.
class FileIndex : public QObject {
    Q_OBJECT

public:
    static constexpr int kFileLimit = 200000;

    explicit FileIndex(QObject* parent = nullptr);
    ~FileIndex() override;

    /// 重新掃描 root；之前的掃描會被取消 / Rescan root; a scan still running is cancelled.
    void rebuild(const QString& root);

    QString root() const { return root_; }
    const QStringList& files() const { return files_; }
    bool isReady() const { return ready_; }

signals:
    void ready();

private:
    void cancelRunning();

    QString root_;
    QStringList files_;
    bool ready_ = false;
    std::shared_ptr<std::atomic_bool> cancel_;
    QFutureWatcher<QStringList>* watcher_ = nullptr;
};

}  // namespace je
