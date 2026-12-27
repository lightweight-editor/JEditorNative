#pragma once

#include "core/RunConfig.h"

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>

#include <atomic>
#include <functional>

namespace je {

/// 一個檔案的覆蓋結果（行號從 1 起算，和 coverage.py 一致）。
/// One file's coverage result; lines are 1-based, as coverage.py reports them.
struct FileCoverage {
    QString path;
    QSet<int> executed;
    QSet<int> missing;
    /// 有分支沒走到的行 / Lines with a branch that was never taken.
    QSet<int> partial;
    int statements = 0;
    int coveredStatements = 0;
    int branches = 0;
    int coveredBranches = 0;
};

/// 整次執行的覆蓋結果，檔案路徑是絕對路徑 / A run's coverage, keyed by absolute file path.
struct CoverageReport {
    QHash<QString, FileCoverage> files;
    int statements = 0;
    int coveredStatements = 0;
    int branches = 0;
    int coveredBranches = 0;
    bool isEmpty() const { return files.isEmpty(); }
};

/// 每行的覆蓋標記 / The coverage mark of one line.
enum class CoverageMark : unsigned char { None, Covered, Missing, Partial };

/// 解析 `coverage json` 的輸出；相對路徑以 root 補成絕對路徑。
/// Parse the output of `coverage json`; relative paths are made absolute against root.
/// toLocal 把遠端執行的絕對路徑換成本機的 / toLocal turns the absolute paths of a remote run into local ones.
CoverageReport parseCoverageJson(const QByteArray& json, const QString& root,
                                 const std::function<QString(const QString&)>& toLocal = {});

/// 某檔案每一行的標記（索引 0 是第 1 行）/ The mark of every line of a file (index 0 is line 1).
QList<CoverageMark> coverageMarks(const FileCoverage& file, int lineCount);

/// 覆蓋率百分比；沒有可計算的項目時回傳 -1 / A percentage, or -1 when there is nothing to count.
double coveragePercent(int covered, int total);

/// 資料夾一列的彙總 / One row of the per-folder summary.
struct CoverageRow {
    QString path;
    bool directory = false;
    int depth = 0;
    int statements = 0;
    int coveredStatements = 0;
    int branches = 0;
    int coveredBranches = 0;
};

/// 依資料夾彙總，資料夾在前、依名稱排序，路徑相對於 root。
/// Summarise by folder, folders first, sorted by name, with paths relative to root.
QList<CoverageRow> coverageTree(const CoverageReport& report, const QString& root);

/// 報表樹的索引在工作執行緒建好，視窗只查詢可見的儲存格。第一列是隱藏的根。
/// Build the tree index off-thread. The view only requests visible cells. Row zero is the hidden root.
struct CoverageNode {
    CoverageRow row;
    int parent = 0;
    int position = 0;
    QList<int> children;
};

struct CaseCoverage {
    int run = 0;
    QString node;
    QString tree;
    QString config;
    bool operator==(const CaseCoverage&) const = default;
};

struct CoverageSnapshot {
    enum class State { Empty, TooLarge, Ready };
    State state = State::Empty;
    QString root;
    QList<CoverageNode> nodes;
    QHash<QString, QList<CoverageMark>> marks;
    bool limited = false;
    /// 開始執行的時間；之後改過的檔案，行號已經對不上 / When the run began. The line numbers no longer fit a file changed since.
    QDateTime measured;
    CaseCoverage source;
    bool forCase(const QString& node, const QString& tree, const QString& config) const;
};

CoverageSnapshot readCoverageSnapshot(const QString& filePath, const QString& workingDirectory,
                                      const QString& projectRoot, const std::atomic_bool& cancel,
                                      const std::function<QString(const QString&)>& toLocal = {});

/// 把一般的執行指令改成在 coverage.py 底下執行（保留直譯器選項，加上分支覆蓋與資料檔）。
/// Turn a run command into one that runs under coverage.py, keeping the interpreter options and
/// adding branch coverage and the data file.
RunCommand withCoverage(const RunConfig& config, RunCommand command, const QString& dataFile);

/// 從 coverage 資料檔輸出 JSON 報告的指令參數 / The arguments that write the JSON report from a data file.
QStringList coverageJsonArguments(const QString& dataFile, const QString& output);

}  // namespace je
