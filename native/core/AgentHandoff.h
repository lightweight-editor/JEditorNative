#pragma once

#include "core/CodeInspection.h"
#include "core/Checkpoints.h"
#include "core/GitCommit.h"
#include "core/GitParse.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace je {

struct ReviewComment;
struct TestCaseResult;

enum class HandoffPurpose { Work, Review, Return };
enum class HandoffDecision { Pending, Accepted, Revise, TakeOver };

struct HandoffCriterion {
    QString text;
    int commentId = 0;
    QString nodeId;
};

struct HandoffInspection {
    QString tree;
    int unseen = -1;
    int outside = 0;
    int reconsider = 0;
    bool operator==(const HandoffInspection&) const = default;
};

bool validScopePath(const QString& rule);
QStringList scopeIntersections(const QStringList& first, const QStringList& second);

struct HandoffReceipt {
    int number = 0;
    int source = 0;
    HandoffPurpose purpose = HandoffPurpose::Work;
    QString terminal;
    QString agentId;
    QDateTime time;
    QList<int> comments;
    std::optional<Checkpoint> point;
    QStringList scope;
    QList<HandoffCriterion> criteria;
    bool hasTests = false;
    QString confirmedTree;
    QDateTime confirmedAt;
    HandoffInspection inspected;
    HandoffDecision decision = HandoffDecision::Pending;
    QDateTime decidedAt;
    QString decidedTree;
    HandoffInspection decidedInspection;
    int decidedRevision = 0;
    QList<int> checkedCriteria;

    void decide(HandoffDecision choice, const QString& tree, int revision, const QList<int>& checked);
    bool acceptedFor(const QString& tree, int revision) const;
};

class HandoffHistory {
public:
    static constexpr int kCapacity = 5;
    const QList<HandoffReceipt>& recent() const { return recent_; }
    const HandoffReceipt* find(int number) const;
    HandoffReceipt* entry(int number);
    bool rememberReview(int number, const QString& tree, const QDateTime& when);
    QList<int> children(int number) const;
    const HandoffReceipt* current() const { return find(selected_); }
    bool select(int number);
    /// 傳回被移除的編號，讓測試面板一併釋放設定 / Return the evicted number so the test panel can release its configuration.
    int record(HandoffReceipt receipt);

private:
    QList<HandoffReceipt> recent_;
    int selected_ = 0;
    int next_ = 1;
};

struct HandoffItem {
    enum class Kind { Comment, Failure, Path, Verification, Scope, Criterion, Coordination, DebugStop };
    Kind kind;
    QString title;
    QString body;
    int commentId = 0;
    QString nodeId = {};
    bool external = false;
    bool included = true;
    int sequenceSession = 0;

    QString text() const;
};

struct HandoffDraft {
    HandoffPurpose purpose = HandoffPurpose::Work;
    int source = 0;
    QString goal;
    int session = 0;
    QList<HandoffItem> items;

    void addComment(const ReviewComment& comment);
    bool addFailure(int run, const TestCaseResult& test);
    void addRetestFailure(const TestCaseResult& test);
    void clear() { *this = {}; }
    QString preview() const;
    QString exceedsLimit(qsizetype bytes) const;
    QStringList testIds() const;
    QList<int> commentIds() const;
    QStringList scope() const;
    QList<HandoffCriterion> criteria() const;
    bool includes(HandoffItem::Kind kind) const;
    bool empty() const { return items.isEmpty() && goal.isEmpty() && !source; }

private:
    bool appendFailure(const TestCaseResult& test);
};

/// 交給代理的問題清單，一行一個：「src/a.py:12:4 error: 訊息 [來源 規則]」；檔案與行依序排列，超過 limit 的只寫數量
/// The problems for an agent, one per line: "src/a.py:12:4 error: message [source rule]", sorted by file and line. Beyond limit only
/// their number is given.
QString problemsText(const ProblemsByFile& problems, const QString& root, int limit);

/// 被擋下的提交：訊息、要提交的檔案與輸出的結尾 / A commit that was refused: its message, the files in it and the end of the output.
QString failedCommitText(const GitCommitRequest& request, const QString& output);

/// 衝突的兩邊各是什麼 / What the two sides of the conflicts are.
struct ConflictOrigin {
    GitOperation operation = GitOperation::None;
    /// 例如「main (1a2b3c4 Fix the total)」/ Such as "main (1a2b3c4 Fix the total)".
    QString yours;
    QString theirs;

    bool operator==(const ConflictOrigin&) const = default;
};
/// 會執行 git 並等它，只能在工作執行緒呼叫 / Runs git and waits for it: workers only.
ConflictOrigin readConflictOrigin(const GitContext& context);
/// 還沒解決的檔案與兩邊的來源；沒有衝突時是空的 / The unresolved files and where both sides come from, or nothing without conflicts.
QString conflictsText(const QList<GitFileStatus>& files, const ConflictOrigin& origin);

}  // namespace je
