#pragma once

#include "core/ProjectScan.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QTimer;

namespace je {

enum class ProjectScope { Project, Sources, Tests };

class FileIndex : public QObject {
    Q_OBJECT

public:
    static constexpr int kFileLimit = 200000;
    /// 沒有人在等的全部比對，之後至少休息它所花時間的這麼多倍；專案再大，也最多用掉一個核心的 5%
    /// After comparing everything with nobody waiting for it, rest for this many times as long as it took. However large the project, that
    /// uses at most 5% of one core.
    static constexpr int kRestFactor = 20;
    static constexpr int kLongestRestMs = 5 * 60 * 1000;
    /// 監看得好好的也偶爾全部比對一次 / Compare everything now and then even while the watching works.
    static constexpr int kTrustMs = 10 * 60 * 1000;

    explicit FileIndex(QObject* parent = nullptr);
    ~FileIndex() override;

    void rebuild(const QString& root, const QStringList& excluded = {});
    void setLayout(const ProjectLayout& layout);
    /// 保留附加根目錄和標記重新掃描 / Rescan the same roots and marks.
    void refresh();
    /// 每次比對前問它哪些路徑有動靜，就不必全部重掃；沒有設定時每次都全部比對
    /// Asked before each comparison which paths were touched, so that not everything has to be scanned. Without it everything is.
    void setTouchedSource(std::function<TouchedPaths()> source) { touched_ = std::move(source); }
    /// 切回視窗時呼叫：監看可能漏掉什麼，但剛比對過就不再全部比對
    /// Called when the window becomes active: the watching may have missed something, unless everything was compared just now.
    void verify();
    /// 在背景和磁碟比對，有差別才更新清單、發出 externalChanges。清單在這段時間仍然可用。
    /// done 在這次呼叫之後才開始的比對結束時執行（專案沒開時立刻執行）；context 消失就不執行。
    /// Compare the list with the disk on a worker; only a difference updates the list and emits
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

    /// 全部比對過幾次，不含第一次建立 / How often everything was compared, not counting the first indexing.
    int fullComparisons() const { return fullComparisons_; }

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
        ProjectUpdate update;
        /// 只看有動靜的路徑時是空的 / Empty when only the touched paths were looked at.
        std::optional<qint64> fullMs;
    };

    void cancelRunning();
    void startDetection();
    void finishDetection();
    /// 還要休息多久才可以再全部比對 / How much longer to rest before everything may be compared again.
    qint64 restLeft() const;
    static void release(QList<Waiter> waiters);

    quint64 generation_ = 0;
    ProjectLayout layout_;
    ProjectFiles files_;
    bool ready_ = false;
    std::shared_ptr<std::atomic_bool> cancel_;
    QFutureWatcher<ProjectFiles>* watcher_ = nullptr;
    QFutureWatcher<Detection>* detector_ = nullptr;
    std::function<TouchedPaths()> touched_;
    /// 欠一次全部比對 / Everything still has to be compared once.
    bool owesFull_ = false;
    QElapsedTimer sinceFull_;
    qint64 fullMs_ = 0;
    int fullComparisons_ = 0;
    QTimer* rest_;
    /// 等目前這次比對，以及等下一次比對的 / Waiting for the running comparison, and for the next one.
    QList<Waiter> waiting_;
    QList<Waiter> queued_;
};

}  // namespace je
