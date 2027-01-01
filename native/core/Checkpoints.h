#pragma once

#include "core/GitWorker.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFuture>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

#include <functional>
#include <memory>
#include <optional>

class QTimer;

namespace je {

/// 檢查點：整個專案在某一刻的內容，存成一棵 Git 樹。有了它，代理改了沒開啟的檔案也查得到、救得回。
/// 樹與內容放在設定資料夾裡，不寫入使用者的倉庫：索引用複本，新物件寫到另外的資料夾，原有的物件只讀不寫。
/// 沒有 Git 的專案，用設定資料夾裡的私有倉庫做同樣的事。
///
/// A checkpoint: the whole project at one moment, kept as a Git tree, so files that an agent changed without anyone
/// opening them can still be compared and recovered. Trees and contents live in the settings folder and nothing is
/// written to the user's repository: the index is a copy, new objects go to a folder of their own, and existing objects
/// are only read. A project without Git gets the same from a private repository in the settings folder.
struct Checkpoint {
    enum class Kind {
        Automatic,  ///< 開專案、發現外部修改時 / On opening the project and when something else changed files.
        Reviewed,   ///< 使用者看完了 / The user has seen everything up to here.
        BeforeRevert,
        Handoff,
    };

    QString tree;
    QDateTime time;
    Kind kind = Kind::Automatic;
    QString label;

    bool operator==(const Checkpoint&) const = default;
};

/// 一個專案的檢查點放在哪裡、怎麼呼叫 git / Where a project's checkpoints are and how git is called for them.
struct CheckpointStore {
    GitContext git;
    QString folder;
    /// 使用者倉庫的索引；私有倉庫時是自己的 / The user repository's index, or the private repository's own.
    QString index;
    /// 沒有 Git 的專案 / A project without Git.
    bool isPrivate = false;

    bool isValid() const { return !folder.isEmpty(); }
    /// 用 git worktree 建立的另一個資料夾 / Another folder made with git worktree.
    bool isLinkedWorktree() const;
};

/// 兩棵樹之間的一個檔案 / One file between two trees.
struct TreeChange {
    enum class Kind { Added, Modified, Deleted, Renamed };

    Kind kind = Kind::Modified;
    QByteArray oldMode;
    QByteArray newMode;
    QString path;
    QString oldPath;  ///< 改名前的路徑，否則和 path 相同 / The path before a rename; otherwise the same as path.
    QByteArray oldBlob;
    QByteArray newBlob;
    int added = 0;
    int removed = 0;
    bool binary = false;

    /// 內容不是檔案本身，不能寫回去 / Its content is not that of a plain file, so it cannot be written back.
    bool isSubmodule() const { return oldMode == "160000" || newMode == "160000"; }
    bool isLink() const { return oldMode == "120000" || newMode == "120000"; }

    bool operator==(const TreeChange&) const = default;
};

/// 分岔點：目前分支從哪個分支的哪裡開始 / The fork point: where the current branch left which other branch.
struct ForkPoint {
    QString tree;
    QString branch;
};

/// 一個資料夾的 git 呼叫方式，可以取消 / How to call git for a folder; can be cancelled.
GitContext checkpointContext(const QString& folder);

// 以下都會執行 git 並等它結束，只能在工作執行緒呼叫 / All of these run git and wait for it: workers only.

/// git.root 是專案資料夾；它在 Git 倉庫裡時改成倉庫的根目錄 / git.root is the project folder; inside a Git repository the store
/// uses that repository's root instead.
CheckpointStore openCheckpointStore(const GitContext& git, const QString& parentFolder, QString* error);
/// 專案現在的樹；沒被忽略的新檔案也算，超過上限的除外 / The tree of the project now, new files that are not ignored
/// included, except those above the limits.
QString snapshotTree(const CheckpointStore& store, QString* error, bool* incomplete = nullptr);
/// 記下一棵樹；和最新的檢查點相同的自動檢查點不重複記 / Record a tree; an automatic one equal to the newest is not repeated.
std::optional<Checkpoint> recordCheckpoint(const CheckpointStore& store, const QString& tree, Checkpoint::Kind kind,
                                           const QString& label = {}, const QDateTime& time = QDateTime::currentDateTimeUtc());
/// 新的在前 / Newest first.
QList<Checkpoint> checkpoints(const CheckpointStore& store);
/// 刪掉過期的檢查點與沒有檢查點用到的內容；最後一次看完的永遠留著。
/// Remove expired checkpoints and contents none of them uses. The last reviewed one always stays.
void pruneCheckpoints(const CheckpointStore& store, int maxDays, qint64 maxBytes, const QDateTime& now = QDateTime::currentDateTimeUtc());
QList<TreeChange> compareTrees(const CheckpointStore& store, const QString& from, const QString& to, QString* error);
/// 需要區分過大和遺失時，先查大小，避免為了預覽讀進整個大檔。
/// Pass oversized to distinguish large files from missing objects without loading large previews.
QHash<QByteArray, QByteArray> readBlobs(const CheckpointStore& store, const QList<QByteArray>& blobs, qint64 maxBlobBytes,
                                       QSet<QByteArray>* oversized = nullptr);
/// 檔案放回工作目錄時的內容，換行與過濾器都已套用 / The content as it would be in the working folder, filters applied.
std::optional<QByteArray> readWorkingContent(const CheckpointStore& store, const QByteArray& blob, const QString& path);
/// 磁碟上的檔案若加入 Git 會是哪個 blob / The blob the file on disk would become in Git.
QByteArray hashWorkingFile(const CheckpointStore& store, const QString& path);
/// 上次提交的樹；還沒有提交時是空的樹 / The last commit's tree, or the empty tree before the first commit.
QString headTree(const CheckpointStore& store);
std::optional<ForkPoint> forkPoint(const CheckpointStore& store);

/// 依序在一條工作執行緒上處理一個專案的檢查點 / Works on one project's checkpoints in order on one worker thread.
class CheckpointQueue final : public QObject {
    Q_OBJECT

public:
    static constexpr int kDefaultDays = 5;
    static constexpr qint64 kDefaultMaxBytes = 200LL * 1024 * 1024;

    explicit CheckpointQueue(QString parentFolder, QObject* parent = nullptr);
    ~CheckpointQueue() override;

    enum class Scope { Repository, ProjectOnly };
    /// 換專案，空的表示沒有專案；還在排隊的工作取消 / Switch project, empty for none; queued work is cancelled.
    void setProject(const QString& folder, Scope scope = Scope::Repository);
    QString project() const { return git_.root; }
    bool hasProject() const { return !git_.root.isEmpty(); }

    /// task 在工作執行緒執行，done 回到這個執行緒；換專案或 context 消失就不呼叫 done。
    /// 儲存區開不了時 store 無效，error 有原因。
    /// task runs on the worker and done back on this thread, unless the project changed or context is gone. When the store
    /// cannot be opened it is invalid and error says why.
    using Task = std::function<void(const CheckpointStore& store, const QString& error)>;
    void run(QObject* context, Task task, std::function<void()> done = {});
    /// 換專案或關掉視窗也照樣做完，給不能丟的紀錄用；這時儲存區要已經開好，而且不能再執行 git
    /// Runs to the end even when the project or the window is closed meanwhile, for records that must not be lost. The store has to be open
    /// already by then, and git cannot be run any more.
    /// 完成通知沿用 run 的專案與接收者檢查 / Completion uses the same project and context guards as run.
    void keep(Task task, QObject* context = nullptr, std::function<void()> done = {});

    /// 記下現在的內容 / Record the current contents.
    void take(Checkpoint::Kind kind, const QString& label = {}, QObject* context = nullptr,
              std::function<void(std::optional<Checkpoint>, const QString& error)> done = {});
    /// 交辦前不能漏掉新檔，否則之後會算成新變動 / Missing new files would count as later changes.
    void takeHandoff(QObject* context, std::function<void(std::optional<Checkpoint>, const QString& error)> done);

    /// 檔案有變動時呼叫：稍後記一次自動檢查點，連續修改時也不會太密 / Call when files changed: takes an automatic checkpoint
    /// a little later, never too often during a long run of changes.
    void scheduleAutomatic();

signals:
    void recorded(const je::Checkpoint& checkpoint);

private:
    void enqueue(QObject* context, Task task, std::function<void()> done, bool always);
    QFuture<void> start(Task task, bool always);

    QString parentFolder_;
    GitContext git_;
    /// 工作執行緒上的儲存區，第一次用到才開 / The worker's store, opened on first use.
    std::shared_ptr<std::optional<CheckpointStore>> store_;
    QTimer* timer_;
    QElapsedTimer sinceAutomatic_;
    qint64 lastCostMs_ = 0;
    bool pruned_ = false;
};

}  // namespace je
