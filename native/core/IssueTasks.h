#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

inline constexpr int kMaxIssueTasks = 100;
inline constexpr qsizetype kMaxIssueOutput = 1024 * 1024;

/// GitHub 上指派給自己的議題，PyCharm Tasks 的「工作」/ A GitHub issue assigned to the user: a task in PyCharm's Tasks.
struct IssueTask {
    int number = 0;
    QString title;
    QString url;
    /// Jira 或 YouTrack 的議題代號，例如 "PROJ-12"；GitHub／GitLab 為空 / A Jira or YouTrack key such as "PROJ-12"; empty for GitHub and GitLab.
    QString key;
};

/// 透過 REST 查詢的議題系統。網址與帳號存在設定；權杖只經環境變數或本次啟動的記憶體。
/// An issue tracker queried over REST. The URL and user live in settings; the token only in the environment
/// or this session's memory.
struct IssueTracker {
    enum class Kind { Jira, YouTrack };
    Kind kind = Kind::Jira;
    QString url;
    /// Jira Cloud 的電子郵件；空白時用個人存取權杖（Bearer）/ The Jira Cloud email; empty means a personal access token (Bearer).
    QString user;
};

inline constexpr char kTrackerUserVariable[] = "JE_TRACKER_USER";
inline constexpr char kTrackerTokenVariable[] = "JE_TRACKER_TOKEN";

/// 只接受 https（或本機 http）且沒有帳密、查詢字串的網址 / Only https, or local http, without credentials or a query.
bool validTrackerUrl(const QString& url);
QStringList trackerCurlArguments(const IssueTracker& tracker);
std::optional<QList<IssueTask>> parseTrackerIssues(const IssueTracker& tracker, const QByteArray& output);

/// 找到的議題 CLI：gh（GitHub）或 glab（GitLab）/ A found issue CLI: gh (GitHub) or glab (GitLab).
struct IssueClient {
    QString program;
    bool gitlab = false;
};

/// 指派給自己的，或所有開啟中的 / Those assigned to the user, or every open one.
enum class IssueScope { Mine, Open };

/// gh issue list 的參數：目前倉庫開啟中的議題，輸出 JSON / The gh issue list arguments: open issues of the current repository, as JSON.
QStringList githubIssueArguments(IssueScope scope = IssueScope::Mine);
/// 輸出不是預期的 JSON 陣列就整份拒絕 / Anything but the expected JSON array is rejected as a whole.
std::optional<QList<IssueTask>> parseGitHubIssues(const QByteArray& output);
/// glab issue list：GitLab 的對應，欄位是 iid、title、web_url。
/// glab issue list, the GitLab counterpart, with the fields iid, title and web_url.
QStringList gitlabIssueArguments(IssueScope scope = IssueScope::Mine);
std::optional<QList<IssueTask>> parseGitLabIssues(const QByteArray& output);

/// 讀一個議題的內文；gh 與 glab 都輸出一個物件 / Read the text of one issue. gh and glab both print one object.
QStringList issueBodyArguments(const IssueClient& client, int number);
std::optional<QString> parseIssueBody(const QByteArray& output);
/// 代號不像議題時是空的 / Empty for a key that does not look like an issue's.
QStringList trackerIssueArguments(const IssueTracker& tracker, const QString& key);
std::optional<QString> parseTrackerBody(const IssueTracker& tracker, const QByteArray& output);

/// 為議題開的分支，例如 "12-fix-login" / The branch for an issue, such as "12-fix-login".
QString issueBranch(const IssueTask& task);
/// 交給代理的說明：標題、連結與內文。內文是別人寫的，使用者送出前會先看到
/// What an agent is told: the title, the link and the text. Others wrote the text, and the user sees it before it is sent.
QString issuePrompt(const IssueTask& task, const QString& body);

/// 工作對應的情境名稱，例如 "#12 Fix login" / The context name of a task, such as "#12 Fix login".
QString taskContextName(const IssueTask& task);

}  // namespace je
