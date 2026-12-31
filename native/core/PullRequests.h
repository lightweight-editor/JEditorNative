#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

// GitHub 的 Pull Requests 工具視窗：全部透過使用者已登入的 gh CLI，編輯器不碰任何權杖。這裡只有命令參數與輸出解析。
// The GitHub Pull Requests tool window. Everything goes through the user's signed-in gh CLI and the editor
// never touches a token; this file only builds arguments and parses output.

inline constexpr int kMaxPullRequests = 100;
inline constexpr qsizetype kMaxPullRequestOutput = 4 * 1024 * 1024;
inline constexpr qsizetype kMaxPullRequestDiff = 16 * 1024 * 1024;
inline constexpr int kMaxPullRequestFiles = 3000;
inline constexpr int kMaxPullRequestComments = 500;
inline constexpr int kMaxPullRequestChecks = 500;

enum class PullRequestState { Open, Closed, Merged, All };
/// 誰的 Pull Request：全部、自己開的、等自己審查的 / Whose pull requests: all, mine, or awaiting my review.
enum class PullRequestScope { All, Mine, ReviewRequested };

/// 清單裡的一筆 Pull Request / One pull request of the list.
struct PullRequest {
    int number = 0;
    QString title;
    QString author;
    QString headRef;
    QString baseRef;
    bool draft = false;
    /// APPROVED、CHANGES_REQUESTED、REVIEW_REQUIRED 或空白 / APPROVED, CHANGES_REQUESTED, REVIEW_REQUIRED or empty.
    QString reviewDecision;
    QDateTime updated;
    QString url;
    /// OPEN、CLOSED 或 MERGED / OPEN, CLOSED or MERGED.
    QString state;
};

enum class CheckOutcome { Passed, Failed, Pending, Skipped };

struct PullRequestCheck {
    QString name;
    CheckOutcome outcome = CheckOutcome::Pending;
    /// 只有 https 連結會留下 / Only an https link is kept.
    QString link;
    /// 有紀錄可讀的工作；0 表示紀錄在別的服務 / The job whose log can be read; 0 when another service keeps the log.
    qint64 job = 0;
    /// GitLab 上工作所在的專案，分叉的管線不在這個專案裡 / The project of a GitLab job; a fork's pipeline is not in this project.
    qint64 project = 0;
};

/// 一則留言或審查；審查的 reviewState 是 APPROVED 等值，留言為空 / A comment or review; reviewState is APPROVED
/// and so on for a review, empty for a comment.
struct PullRequestComment {
    QString author;
    QString body;
    QString reviewState;
    QDateTime created;
};

struct PullRequestDetails {
    PullRequest summary;
    QString body;
    int additions = 0;
    int deletions = 0;
    QList<PullRequestCheck> checks;
    /// 留言與審查依時間排序 / Comments and reviews in time order.
    QList<PullRequestComment> comments;
    QString head;  ///< GitLab 才有：來源分支最新的 commit / Only from GitLab: the newest commit of the source branch.
};

struct CheckCounts {
    int passed = 0;
    int failed = 0;
    int pending = 0;
    int skipped = 0;

    bool operator==(const CheckCounts&) const = default;
};

/// 從一個分支開的 PR 或 MR，只有判斷進度要的部分 / A pull or merge request made from a branch, with only what tells how far it is.
struct BranchRequest {
    int number = 0;
    /// OPEN、CLOSED 或 MERGED / OPEN, CLOSED or MERGED.
    QString state;
    /// 它最後的提交 / Its last commit.
    QString commit;
    QString url;
    bool fromFork = false;
    CheckCounts checks;
    /// 本機的分支在合併之後又往前走了 / The branch here went on after the merge.
    bool hasLaterCommits = false;

    bool operator==(const BranchRequest&) const = default;
};

/// 一個檔案在統一差異裡的段落 / One file's section of a unified diff.
struct FileDiff {
    QString path;
    QString oldPath;
    QString text;
};

/// 由差異區塊拼出的前後文字；區塊之間以一行省略號分隔 / The before and after text rebuilt from the hunks, with
/// one ellipsis line between hunks.
struct DiffSides {
    QString before;
    QString after;
    bool hasHunks = false;
};

/// 建立 Pull Request 的輸入 / What creating a pull request needs.
struct PullRequestDraft {
    QString base;
    QString head;
    QString title;
    bool draft = false;
};

/// gh 失敗的原因，用來顯示清楚的說明 / Why gh failed, for a clear message.
enum class GhFailure { NotSignedIn, NoGitHubRemote, Other };

QStringList ghAuthStatusArguments();
QStringList pullRequestListArguments(PullRequestState state, PullRequestScope scope);
/// 輸出不是預期的 JSON 陣列就整份拒絕 / Anything but the expected JSON array is rejected as a whole.
std::optional<QList<PullRequest>> parsePullRequests(const QByteArray& output);
/// 篩選框：比對編號（#12 或 !12）、標題、作者與分支，不分大小寫
/// The filter box: number (#12 or !12), title, author and branches, ignoring case.
bool pullRequestMatches(const PullRequest& request, const QString& filter);

/// 送給 gh 與 glab 的環境：不詢問、不檢查更新、不上色，git 缺帳密時直接失敗
/// The environment for gh and glab: no prompts, no update check, no colour, and git fails instead of asking for credentials.
QProcessEnvironment forgeEnvironment(QProcessEnvironment environment);

/// 分支名稱不合法時是空的 / Empty for a name that is no branch name.
QStringList branchPullRequestsArguments(const QString& branch);
QList<BranchRequest> parseBranchPullRequests(const QByteArray& output);

QStringList pullRequestViewArguments(int number);
std::optional<PullRequestDetails> parsePullRequestDetails(const QByteArray& output);
/// 從 GitHub Actions 的網址取出工作編號；不是就是 0 / The job's number from a GitHub Actions link, or 0 for any other link.
qint64 actionsJob(const QString& link);
CheckCounts countChecks(const QList<PullRequestCheck>& checks);

QStringList pullRequestFilesArguments(int number);
/// gh pr diff --name-only：每行一個路徑 / gh pr diff --name-only: one path per line.
QStringList parseChangedFiles(const QByteArray& output);
QStringList pullRequestDiffArguments(int number);
/// 依 "diff --git" 標頭把整份差異切成每個檔案一段 / Split a whole diff at its "diff --git" headers, one section per file.
QList<FileDiff> splitUnifiedDiff(const QString& diff);
DiffSides diffSides(const QString& fileDiff);

QStringList pullRequestCheckoutArguments(int number);
/// 本文由標準輸入傳入（--body-file -），不受命令列長度限制；輸入不合法時回傳空清單。
/// The body goes through standard input (--body-file -), free of command-line length limits. Invalid input
/// gives an empty list.
QStringList pullRequestCreateArguments(const PullRequestDraft& draft);
/// 分支名稱不可為空、以 - 開頭、含空白或控制字元 / A branch name is not empty, does not start with -, and has no
/// whitespace or control characters.
bool validBranchName(const QString& name);
/// 完整的提交編號 / A whole commit id.
bool isCommitId(const QString& text);
/// `git for-each-ref --format=%(refname:lstrip=3) refs/remotes` 的分支名稱，去掉 HEAD 與重複。
/// The branch names of `git for-each-ref --format=%(refname:lstrip=3) refs/remotes`, without HEAD or duplicates.
QStringList parseRemoteBranchNames(const QByteArray& output);
/// 預設的目標分支：main、master、develop，否則第一個 / The default base: main, master, develop, else the first.
QString defaultBaseBranch(const QStringList& branches);

GhFailure classifyGhFailure(const QString& errorText);

}  // namespace je
