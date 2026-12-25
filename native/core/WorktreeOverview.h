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

/// 一個工作樹現在的樣子 / What a worktree looks like now.
struct WorktreeState {
    int changes = 0;
    int unseen = 0;
    /// 最後一次改檔案或提交的時間 / When a file was last changed or committed.
    QDateTime changed;
    std::optional<TestRecord> tests;
    QString error;

    /// 測試開始之後內容又變了 / The content changed after the tests began.
    bool testsAreOld() const { return tests && tests->began < changed; }
    bool operator==(const WorktreeState&) const = default;
};

/// 和審查視窗用同一個起點，數字才會一致。會執行 git 並等它，只能在工作執行緒呼叫。
/// Starts from the same point as the review window, so the numbers agree. Runs git and waits for it: workers only.
WorktreeState readWorktreeState(const GitContext& git, const QString& checkpointsFolder);

}  // namespace je
