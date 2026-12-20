#pragma once

#include "core/GitRebase.h"
#include "core/GitRepository.h"

#include <QObject>
#include <QStringList>

#include <functional>

class QWidget;

namespace je {

/// Git 的變基：Git › Rebase… 對話框、Git Log 的「Interactively Rebase from Here…」與 Squash／Drop／改訊息的捷徑。
/// 先檢查（未提交的修改、合併提交、已推送），再在寫入通道上以準備好的待辦清單執行；停在衝突或 edit 時發出
/// stopped，由 Commit 工具視窗的 Continue／Skip／Abort 收尾。
/// Git rebasing: the Git › Rebase… dialog, the Git Log's "Interactively Rebase from Here…" and its squash, drop and
/// reword shortcuts. It checks first (uncommitted changes, merge commits, pushed commits), then runs on the write lane
/// with a prepared todo; when git stops at a conflict or an edit it emits stopped, and the Commit tool window's
/// Continue, Skip and Abort finish the job.
class GitRebaseFlow : public QObject {
    Q_OBJECT

public:
    using SaveAll = std::function<bool(std::function<void()>)>;

    /// 以 repository 為父物件，Git Log 才能用 find() 找到同一個 / Parented to the repository so the Git Log can find() it.
    GitRebaseFlow(QWidget* window, GitRepository* repository, SaveAll saveAll);

    static GitRebaseFlow* find(GitRepository* repository);

    /// Git › Rebase…：選上游與是否互動；upstream 非空時預先填好（分支彈出選單的 Rebase Current onto）。
    /// Git › Rebase…: choose the upstream and whether to go interactive; a non-empty upstream is filled in (the branch
    /// popup's Rebase Current onto).
    void showRebaseDialog(const QString& upstream = {});
    /// Git Log 選取的提交（清單順序，新的在前）。Pick 開啟互動式變基視窗；Squash 先排好再開；Drop 確認後直接執行。
    /// The commits selected in the Git Log, in list order (newest first). Pick opens the interactive rebase window;
    /// Squash presets it first; Drop runs at once after a confirmation.
    void rebaseCommits(const QStringList& hashes, RebaseAction preset);
    /// 改一個較早提交的訊息 / Edit the message of an earlier commit.
    void rewordCommit(const QString& hash);

signals:
    void message(const QString& text);
    /// 變基停在衝突或 edit / The rebase stopped at a conflict or an edit.
    void stopped(bool conflicts);

private:
    struct Request {
        QString upstream;
        bool fromCommit = false;
        bool interactive = true;
        QStringList selected;
        RebaseAction preset = RebaseAction::Pick;
        /// 開始讀取時的倉庫狀態；真正執行前若變了就放棄 / The repository state when loading began; if it changed by
        /// the time the rebase would run, it is abandoned.
        GitRepository::Checkpoint expected{};
    };

    void load(const Request& request);
    void loaded(const Request& request, const RebaseRange& range);
    bool confirm(const Request& request, const RebaseRange& range, bool* autostash);
    void askMessageAndStart(const Request& request, const RebaseRange& range, bool autostash);
    void openDialog(const Request& request, const RebaseRange& range, bool autostash);
    void start(const Request& request, const RebaseRange& range, const QList<RebaseEntry>& plan, bool autostash);
    void finish(const RebaseOutcome& outcome);
    bool requireIdle();

    QWidget* window_;
    GitRepository* repository_;
    SaveAll saveAll_;
};

}  // namespace je
