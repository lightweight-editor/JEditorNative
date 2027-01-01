#pragma once

#include "core/CaseSequence.h"
#include "core/TestConditions.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <optional>

namespace je {

/// 一個測試的結果 / One test's result.
struct TestCaseResult {
    enum class Outcome { Passed, Failed, Error, Skipped };

    /// 測試檔在載入後相對於啟動目錄 / Loading a report rebases file names to the launch directory.
    QString file;
    /// 類別名稱；模組層級的測試為空 / The class name; empty for a module-level test.
    QString className;
    QString name;
    /// pytest 的節點 id，例如 tests/test_a.py::TestX::test_y / pytest's node id.
    QString nodeId;
    /// 測試定義所在的行（0 起算，未知時 -1）/ The test's definition line, 0-based, -1 when unknown.
    int line = -1;
    Outcome outcome = Outcome::Passed;
    double seconds = 0.0;
    QString message;
    QString details;
};

/// 一次測試，給 AI 用戶端用編號查詢；使用者自己開始的也有編號。
/// One test run, which AI clients ask about by its number; runs the user starts have one too.
struct TestSession {
    enum class State { Preparing, Running, Finished };

    int id = 0;
    QString title;
    State state = State::Preparing;
    QString summary;
    QList<TestCaseResult> cases;
    /// 沒有結果可列時，輸出的最後幾行 / The last lines of the output when there are no results to list.
    QString output;
    QDateTime began;
    /// 跑到最後並有結果 / It ran to its end and has results.
    bool complete = false;
    /// 指定節點的結果不能取代原組態紀錄 / A targeted rerun must not replace the configuration's record.
    bool subset = false;
    bool currentProject = true;
};

/// 一次 pytest 執行的摘要 / The summary of one pytest run.
struct TestRunSummary {
    int passed = 0;
    int failed = 0;
    int errors = 0;
    int skipped = 0;
    double seconds = 0.0;
};

/// 解析 pytest 以 `-o junit_family=xunit1` 寫出的 JUnit XML（帶有 file 與 line 屬性）。
/// Parse the JUnit XML pytest writes with `-o junit_family=xunit1`, which carries file and line attributes.
QList<TestCaseResult> parseJUnitXml(const QByteArray& xml);

/// 讀取大型報告時直接串流 XML，切勿把不完整的報告當成通過的測試。
/// Stream large XML reports. Never present a partial report as a successful test run.
struct TestReport {
    enum class State { Complete, Unavailable, Invalid, TooLarge, Cancelled };
    State state = State::Unavailable;
    QList<TestCaseResult> cases;
    TestRunSummary summary;
    QStringList failed;
    QHash<QString, TestConditions> conditions;
    CaseSequence sequence;
};

/// toLocal 把遠端執行的路徑換成本機的 / toLocal turns the paths of a remote run into local ones.
TestReport readTestReport(const QString& path, const std::atomic_bool& cancel, const QString& workingDirectory = {},
                          const std::function<QString(const QString&)>& toLocal = {});

struct TestInvocation {
    QStringList arguments;
    QString display;
    QString error;
};

/// 只在背景呼叫。重跑時將節點清單放進本次測試的暫存資料夾，避免超出命令列長度。
/// Worker only. A per-run file carries rerun targets beyond the command line length limit.
TestInvocation prepareTestInvocation(const QStringList& arguments, const QStringList& targets, const QString& report);

/// 只跑一個測試的參數，保留原本指令的選項；偵錯用，所以不寫報告。target 是 `檔案::類別::函式`。
/// The arguments that run one test and keep the options of the original command. For debugging, so no report is written.
/// target is file::Class::function.
QStringList singleTestArguments(const QStringList& arguments, const QString& target);

TestRunSummary summarize(const QList<TestCaseResult>& results);

/// 逐一核對完整節點。重複的結果和意外多跑的案例都算多餘。
/// Match full node IDs once. Duplicates and unexpected cases both count as extra.
struct TestTargetMatch {
    int passed = 0;
    int failed = 0;
    int skipped = 0;
    int missing = 0;
    int extra = 0;
    int errors = 0;
};

TestTargetMatch matchTestTargets(const QStringList& targets, const QList<TestCaseResult>& results);

struct TargetObservation {
    enum class State { Pending, Passed, Failed, Error, Skipped, Missing, Incomplete, Cancelled, ProcessError, LaunchError };
    State state = State::Pending;
    int session = 0;
    QDateTime began;
    double seconds = 0;
    QString node;
    QString tree;
    TestConditions conditions;
    int definitionLine = -1;
    QString failurePath;
    int failureLine = -1;
};

struct TargetEvidence {
    enum class Change { None, Fixed, StillFailed, Regressed, Recovered, Changed, Unknown, Skipped, Added, Removed };
    TargetObservation current;
    TargetObservation previous;
    bool confirmed = false;
    void record(TargetObservation observation, bool reliable);
    void confirm() { confirmed = true; }
    Change change() const;
};

struct TargetBatch {
    QHash<QString, TargetObservation> targets;
    QStringList unexpected;
};

enum class ReproductionStatus { Reproduced, NotReproduced, Changed, Unknown };
ReproductionStatus compareRuns(const TargetObservation& old, const TargetObservation& candidate,
                               const QString& expectedLocation, const QString& description);

TargetBatch observeTargets(const QStringList& ids, const QList<TestCaseResult>& results, int session, const QDateTime& began);

struct TestList {
    QString source;
    QString version;
    QStringList ids;
};

QString encodeTestList(const TestList& list);
std::optional<TestList> decodeTestList(const QString& data);
QStringList resolveTestList(const TestList& list, const QList<TestCaseResult>& local);
bool validTestNode(const QString& id);
bool testFilesInside(const QString& project, const QString& directory, const QStringList& ids);

/// 失敗訊息裡最後一個 "path:line:" 位置（行從 0 起算），用來跳到出錯的那一行。
/// The last "path:line:" location in a failure's text (0-based line), used to jump to the failing line.
std::optional<std::pair<QString, int>> failureLocation(const QString& details);

/// 失敗與錯誤的測試寫成文字，給 AI 用戶端：節點 id、出錯的位置與追蹤訊息的結尾，最多 limit 個。
/// The failed tests as text for AI clients: node id, failing place and the end of the traceback, for at most limit tests.
QString failuresText(const QList<TestCaseResult>& results, int limit);

/// pytest 需要的額外參數：寫 JUnit XML 到 path，並用帶有行號的 xunit1 格式。
/// The extra pytest arguments: write JUnit XML to path, in the xunit1 flavour that has line numbers.
QStringList junitArguments(const QString& path);

/// 在 pytest 指令裡找出 "pytest" 之前（含）的部分，用來換掉要跑的目標。
/// The part of a pytest command up to and including "pytest", so the targets can be replaced.
QStringList pytestPrefix(const QStringList& arguments);
QStringList pytestSelectionOptions(const QStringList& arguments, qsizetype from);

}  // namespace je
