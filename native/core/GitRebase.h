#pragma once

#include "core/GitWorker.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

namespace je {

/// 互動式變基每一列的動作，和 git 的待辦清單相同 / The action of one interactive rebase row, as in git's todo.
enum class RebaseAction { Pick, Reword, Edit, Squash, Fixup, Drop };

/// 動作在待辦清單裡的名稱（pick、reword…）/ The action's name in the todo (pick, reword, …).
QString rebaseActionName(RebaseAction action);
/// 由名稱或縮寫（p、r…）找動作；不認得時回傳 false / Look up an action by name or abbreviation; false when unknown.
bool parseRebaseAction(const QString& word, RebaseAction* action);

/// 變基範圍裡的一個提交與使用者對它的安排 / One commit of the rebase range and what the user plans for it.
struct RebaseEntry {
    QString hash;
    QString shortHash;
    QString author;
    qint64 time = 0;
    QString subject;
    /// 原本完整的提交訊息 / The commit's full original message.
    QString message;
    /// 已經在某個遠端分支上 / Already on some remote branch.
    bool pushed = false;
    RebaseAction action = RebaseAction::Pick;
    /// reword 的新訊息；在一組 squash 的開頭那列，則是合併後提交的訊息。
    /// The new message of a reword; on the first row of a squash group, the message of the combined commit.
    QString newMessage;
};

/// 由 base（不含）到 HEAD 的提交，舊的在前，和 git 的待辦清單同序。
/// The commits after base up to HEAD, oldest first, in the order of git's todo.
struct RebaseRange {
    /// 變基的上游；空字串表示從第一個提交開始（--root）/ The rebase upstream; empty means from the first commit (--root).
    QString upstream;
    QList<RebaseEntry> entries;
    bool hasMerges = false;
    /// 有尚未提交的已追蹤修改 / There are uncommitted changes to tracked files.
    bool dirty = false;
    QString error;
};

/// 讀取 upstream..HEAD 的提交（略過上游已有的相同修改，和 git rebase 一樣）；upstream 為空時讀整個歷史。
/// 僅限背景工作。
/// Read the commits of upstream..HEAD, leaving out changes the upstream already has as git rebase does;
/// an empty upstream reads the whole history. Worker threads only.
RebaseRange readRebaseRange(const GitContext& context, const QString& upstream);

/// 由某個提交開始變基時的上游：它的父提交；沒有父提交時為空字串（--root）。
/// 這個提交必須在目前的 HEAD 歷史上而且不是合併提交，否則 error 說明原因。僅限背景工作。
/// The upstream for a rebase that starts at a commit: its parent, or an empty string (--root) for a root
/// commit. The commit must be in HEAD's history and not a merge, otherwise error says why. Worker threads only.
QString upstreamOfCommit(const GitContext& context, const QString& hash, QString* error);

/// 解析 `git log -z --format=…`（rebaseLogFormat）的輸出 / Parse `git log -z` output in rebaseLogFormat().
QString rebaseLogFormat();
QList<RebaseEntry> parseRebaseLog(const QByteArray& output);

/// 一組 squash 的開頭列：往上找第一個不是 squash、fixup、drop 的列；找不到時為 -1。
/// The head of a squash group: the nearest row above that is not squash, fixup or drop; -1 when none.
int rebaseGroupHead(const QList<RebaseEntry>& plan, int row);
/// 這組有沒有 squash 列（只有 fixup 時沿用開頭的訊息）/ Whether the group has a squash row; with only
/// fixups the head's message stays.
bool rebaseGroupHasSquash(const QList<RebaseEntry>& plan, int head);
/// git 預設的合併訊息：開頭與各 squash 列的訊息以空行相接 / git's default combined message: the head's and
/// each squash row's messages joined by blank lines.
QString defaultSquashMessage(const QList<RebaseEntry>& plan, int head);
/// 這組最後提交的訊息；沒有要改時回傳空字串。有 squash 時，開頭列的 newMessage 若空白或等於原訊息就用預設的合併訊息。
/// The final message of a group, or empty when it stays as is. With a squash, a head newMessage that is blank or
/// equals the original message means the default combined message.
QString rebaseGroupMessage(const QList<RebaseEntry>& plan, int head);

/// 檢查安排是否可行，可行時回傳空字串 / Check the plan; an empty string when it can run.
QString validateRebasePlan(const QList<RebaseEntry>& plan);
/// 安排和原本完全相同（全部 pick、順序不變、沒改訊息）/ The plan changes nothing.
bool isUnchangedRebasePlan(const QList<RebaseEntry>& plan, const QList<RebaseEntry>& original);

/// 依選取的提交預先排好計畫：squash 把其餘選取的提交移到最舊那個之後並設為 squash，其他動作只設定動作。
/// Preset a plan for the selected commits: squash moves the other selected commits right after the oldest
/// one and marks them squash; other actions just set the action.
QList<RebaseEntry> presetRebasePlan(QList<RebaseEntry> plan, const QSet<QString>& selected, RebaseAction action);

/// 交給 git 的內容：待辦清單與依序的訊息檔 / What git is given: the todo and the message files, in order.
struct RebaseScript {
    QString todo;
    QStringList messages;
};

/// 訊息檔放在 git 資料夾下的這個子資料夾 / The message files live in this folder of the git directory.
inline constexpr char kRebaseFolder[] = "jeditor-rebase";

/// 產生待辦清單。reword 與 squash 都改成 pick／fixup 加上一行 exec，以 `git commit --amend -F` 套用準備好的
/// 訊息：不必開編輯器，停下來解完衝突再繼續時也一樣有效。
/// Build the todo. reword and squash become pick/fixup plus an exec line that applies the prepared message
/// with `git commit --amend -F`: no editor is needed, and it still works after stopping for a conflict.
RebaseScript buildRebaseScript(const QList<RebaseEntry>& plan);

/// 待辦清單的一行 / One line of a todo.
struct RebaseTodoLine {
    QString command;
    QString argument;
};

/// 解析待辦清單（略過註解與空行）/ Parse a todo, skipping comments and blank lines.
QList<RebaseTodoLine> parseRebaseTodo(const QString& text);

/// 變基的結果 / The outcome of a rebase.
struct RebaseOutcome {
    bool ok = false;
    /// 停在衝突或 edit，變基還在進行 / Stopped at a conflict or an edit; the rebase is still in progress.
    bool stopped = false;
    bool conflicts = false;
    /// 停下來的那一行，例如 "edit 1a2b3c4 subject" / The line it stopped at, such as "edit 1a2b3c4 subject".
    QString stoppedAt;
    QString output;
};

/// 以準備好的待辦清單執行 `git rebase -i`：GIT_SEQUENCE_EDITOR 只把 git 的清單換成我們的檔案，
/// GIT_EDITOR 為 true，所以絕不會開編輯器。僅限背景工作（寫入通道）。
/// Run `git rebase -i` with the prepared todo: GIT_SEQUENCE_EDITOR only replaces git's list with our file
/// and GIT_EDITOR is true, so no editor ever opens. Worker threads only (the write lane).
RebaseOutcome runInteractiveRebase(const GitContext& context, const QString& upstream, const QList<RebaseEntry>& plan,
                                   bool autostash);

/// 變基停下或結束後的狀態 / The state after a rebase stops or ends.
RebaseOutcome readRebaseState(const GitContext& context, bool ok, const QString& output);

}  // namespace je
