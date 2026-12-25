#pragma once

#include "core/ProjectLayout.h"

#include <QFutureWatcher>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

namespace je {

/// 掃描時略過的資料夾（版本控制、虛擬環境、快取、建置輸出）。
/// Folders skipped while scanning: version control, virtual environments, caches, build output.
bool isIgnoredDirectory(const QString& name);

/// 列出專案裡的檔案（相對路徑，以 / 分隔），最多 limit 個；cancel 為真時提早結束。
/// List '/'-separated project files up to limit, stopping as soon as cancel is set.
QStringList scanProjectFiles(const QString& root, int limit, const std::atomic_bool* cancel = nullptr,
                             const QStringList& excluded = {});

QStringList scanProjectFiles(const ProjectLayout& layout, int limit, const std::atomic_bool* cancel = nullptr);

enum class ProjectScope { Project, Sources, Tests };

/// 路徑字串共享儲存空間，GUI 切換範圍只換清單，不需要重新篩過每個檔案。
/// Scope lists share their path strings. Switching scopes on the GUI never walks the files.
struct ProjectFiles {
    QStringList all;
    QStringList sources;
    QStringList tests;
    /// 和 all 同順序：每個檔案的時間與大小合成的 8 個位元組，用來看出外部修改。
    /// In the order of all: eight bytes per file from its time and size, to notice changes made elsewhere.
    QList<quint64> stamps;
};

/// 兩次掃描之間的差別（相對路徑）/ What differs between two scans, as relative paths.
struct ProjectChanges {
    QStringList created;
    QStringList changed;
    QStringList deleted;

    bool isEmpty() const { return created.isEmpty() && changed.isEmpty() && deleted.isEmpty(); }
    qsizetype size() const { return created.size() + changed.size() + deleted.size(); }
};

ProjectChanges compareProjectFiles(const ProjectFiles& before, const ProjectFiles& after);

class FileIndex : public QObject {
    Q_OBJECT

public:
    static constexpr int kFileLimit = 200000;

    explicit FileIndex(QObject* parent = nullptr);
    ~FileIndex() override;

    void rebuild(const QString& root, const QStringList& excluded = {});
    void setLayout(const ProjectLayout& layout);
    /// 保留附加根目錄和標記重新掃描 / Rescan the same roots and marks.
    void refresh();
    /// 在背景重新掃描並和目前的清單比對，有差別才更新清單、發出 externalChanges。清單在這段時間仍然可用。
    /// done 在這次呼叫之後才開始的比對結束時執行（專案沒開時立刻執行）；context 消失就不執行。
    /// Scan again on a worker and compare with the current list; only a difference updates the list and emits
    /// externalChanges. The list stays usable meanwhile. done runs when a comparison that began after this call ends (at
    /// once without a project), and never after context is gone.
    void detectChanges(QObject* context = nullptr, std::function<void()> done = {});

    quint64 generation() const { return generation_; }
    const ProjectLayout& layout() const { return layout_; }
    QString root() const { return layout_.root(); }
    QStringList excluded() const { return layout_.excluded(); }
    const QStringList& files(ProjectScope scope = ProjectScope::Project) const;
    bool isReady() const { return ready_; }
    bool isIndexing() const { return watcher_ != nullptr; }

signals:
    void projectChanged();
    void rebuilding();
    void cancelled();
    void ready();
    /// 檔案在磁碟上變了：可能是別的程式，也可能是這個編輯器存檔。
    /// Files changed on disk, by another program or by this editor saving.
    void externalChanges(const je::ProjectChanges& changes);

private:
    struct Waiter {
        QPointer<QObject> context;
        bool hasContext = false;
        std::function<void()> done;
    };
    struct Detection {
        ProjectFiles files;
        ProjectChanges changes;
    };

    void cancelRunning();
    void startDetection();
    void finishDetection();
    static void release(QList<Waiter> waiters);

    quint64 generation_ = 0;
    ProjectLayout layout_;
    ProjectFiles files_;
    bool ready_ = false;
    std::shared_ptr<std::atomic_bool> cancel_;
    QFutureWatcher<ProjectFiles>* watcher_ = nullptr;
    QFutureWatcher<Detection>* detector_ = nullptr;
    /// 等目前這次比對，以及等下一次比對的 / Waiting for the running comparison, and for the next one.
    QList<Waiter> waiting_;
    QList<Waiter> queued_;
};

}  // namespace je
