#pragma once

#include <QList>
#include <QStringList>

#include <atomic>

namespace je {

struct TestReport;

enum class CaseOutcome { Unknown, Passed, Failed, Skipped };
enum class CaseStage { None, Setup, Call, Teardown };
enum class SequenceIssue { None, NoEvents, TooManySteps, TooLarge, Invalid, Incomplete, Overlap, Retry, Parallel, ReportMismatch };

struct CaseStep {
    QString node;
    int occurrence = 1;
    // 次序和報告索引從零起算，-1 表示尚未觀察到。 / Orders and report indices are zero based, -1 if unobserved.
    int collected = -1;
    int started = -1;
    int finished = -1;
    int reportIndex = -1;
    CaseOutcome setup = CaseOutcome::Unknown;
    CaseOutcome call = CaseOutcome::Unknown;
    CaseOutcome teardown = CaseOutcome::Unknown;

    CaseStage failureStage() const;
    bool passed() const;
};

struct CaseSequence {
    static constexpr int kMaxSteps = 5000;
    static constexpr int kMaxBytes = 4 * 1024 * 1024;

    QStringList requested;
    // 依實際開始順序排列，尚未開始的放在最後。 / Start order, followed by collected cases that never started.
    QList<CaseStep> steps;
    SequenceIssue issue = SequenceIssue::NoEvents;
    int issueIndex = -1;
    // 設定檔也能篩掉案例，僅檢查命令列會漏掉。 / Project settings can filter cases without a command-line option.
    bool deselected = false;

    bool complete() const;
    // 跳過或次序不符不能當成重現證據。 / Skips and order mismatches cannot establish reproduction.
    bool reliable() const;
    int firstMismatch() const;
    QStringList actual() const;
};

struct SequenceComparison {
    bool comparable = false;
    int firstDivergence = -1;
    CaseStage stage = CaseStage::None;
    CaseOutcome target = CaseOutcome::Unknown;
    // 缺席取前次索引，新增及換序取後次索引。 / Missing indices refer to before, added and moved to after.
    QList<int> added;
    QList<int> missing;
    QList<int> moved;
};

QString sequenceIssueText(SequenceIssue issue);
CaseSequence readCaseSequence(const QString& path, const TestReport& report, const std::atomic_bool& cancel);
// 目標預設為最後一步。條件和版本由呼叫端另行比對。 / Targets default to the final step. Callers check version and conditions.
SequenceComparison compareSequences(const CaseSequence& before, const CaseSequence& after, int beforeTarget = -1,
                                    int afterTarget = -1);

}  // namespace je
