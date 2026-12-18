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
};

/// 找到的議題 CLI：gh（GitHub）或 glab（GitLab）/ A found issue CLI: gh (GitHub) or glab (GitLab).
struct IssueClient {
    QString program;
    bool gitlab = false;
};

/// gh issue list 的參數：目前倉庫、指派給自己、開啟中的議題，輸出 JSON。
/// The gh issue list arguments: open issues of the current repository assigned to the user, as JSON.
QStringList githubIssueArguments();
/// 輸出不是預期的 JSON 陣列就整份拒絕 / Anything but the expected JSON array is rejected as a whole.
std::optional<QList<IssueTask>> parseGitHubIssues(const QByteArray& output);
/// glab issue list：GitLab 的對應，欄位是 iid、title、web_url。
/// glab issue list, the GitLab counterpart, with the fields iid, title and web_url.
QStringList gitlabIssueArguments();
std::optional<QList<IssueTask>> parseGitLabIssues(const QByteArray& output);

/// 工作對應的情境名稱，例如 "#12 Fix login" / The context name of a task, such as "#12 Fix login".
QString taskContextName(const IssueTask& task);

}  // namespace je
