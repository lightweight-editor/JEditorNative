#pragma once

#include "core/Checkpoints.h"

#include <QDateTime>
#include <QString>

#include <optional>

namespace je {

/// 一個專案最近一次測試的結果，和檢查點放在一起，別的視窗與行程也讀得到。
/// The result of a project's latest test run. It is kept with the checkpoints, so other windows and processes can read it.
struct TestRecord {
    QString title;
    int passed = 0;
    int failed = 0;
    QDateTime began;

    bool operator==(const TestRecord&) const = default;
};

bool saveTestRecord(const CheckpointStore& store, const TestRecord& record);
std::optional<TestRecord> readTestRecord(const CheckpointStore& store);

/// 代理自己寫的一行進度，也和檢查點放在一起，不寫進倉庫。
/// One line that an agent wrote about its progress, kept with the checkpoints as well and never in the repository.
struct ProgressNote {
    QString text;
    /// 它說可以審查了 / It says that its changes are ready for review.
    bool ready = false;
    QDateTime at;

    bool operator==(const ProgressNote&) const = default;
};

/// 只留一行，太長的截掉；空白的會清掉原本的 / Kept to one line of limited length; an empty text removes the note.
bool saveProgressNote(const CheckpointStore& store, const ProgressNote& note);
std::optional<ProgressNote> readProgressNote(const CheckpointStore& store);

/// 一個工作樹現在的樣子 / What a worktree looks like now.
struct WorktreeState {
    int changes = 0;
    int unseen = 0;
    /// 最後一次改檔案或提交的時間 / When a file was last changed or committed.
    QDateTime changed;
    std::optional<TestRecord> tests;
    std::optional<ProgressNote> progress;
    QString error;

    /// 測試開始之後內容又變了 / The content changed after the tests began.
    bool testsAreOld() const { return tests && tests->began < changed; }
    /// 都看完之後就不用再提 / Once everything was seen there is no need to say so.
    bool waitsForReview() const { return progress && progress->ready && unseen > 0; }
    bool operator==(const WorktreeState&) const = default;
};

/// 和審查視窗用同一個起點，數字才會一致。會執行 git 並等它，只能在工作執行緒呼叫。
/// Starts from the same point as the review window, so the numbers agree. Runs git and waits for it: workers only.
/// countOwn 是「自己改的算看過」/ countOwn: the user's own changes count as seen.
WorktreeState readWorktreeState(const GitContext& git, const QString& checkpointsFolder, bool countOwn = true);

}  // namespace je
