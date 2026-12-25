#pragma once

#include "core/PullRequests.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

// GitLab 的 Merge Request，全部透過使用者已登入的 glab CLI。清單與內容走 `glab api`：REST 的 JSON 欄位有文件、各版 glab 都一樣；
// 結果轉成和 GitHub 相同的型別，畫面只需要一份。
// GitLab merge requests, all through the user's signed-in glab CLI. The list and contents go through `glab api`, whose
// REST fields are documented and the same in every glab release. Results use the GitHub types, so one view shows both.

enum class Forge { GitHub, GitLab };

/// 從 `git remote -v` 的主機名稱判斷，origin 優先；自架而名稱看不出來時沒有值。
/// Tells the forge from the host names of `git remote -v`, origin first; empty for a self-hosted name that does not say.
std::optional<Forge> forgeOfRemotes(const QByteArray& remotes);

QStringList mergeRequestListArguments(PullRequestState state, PullRequestScope scope);
/// 輸出不是預期的 JSON 陣列就整份拒絕 / Anything but the expected JSON array is rejected as a whole.
std::optional<QList<PullRequest>> parseMergeRequests(const QByteArray& output);

/// 最新管線的位置；沒有管線時 id 為 0 / Where the newest pipeline is; id is 0 without one.
struct PipelineRef {
    qint64 id = 0;
    qint64 project = 0;
};
struct MergeRequestDetails {
    PullRequestDetails details;
    PipelineRef pipeline;
};
/// 分支名稱不合法時是空的 / Empty for a name that is no branch name.
QStringList branchMergeRequestsArguments(const QString& branch);
/// 不含檢查結果，GitLab 要另外問 / Without the checks, which GitLab wants to be asked for separately.
QList<BranchRequest> parseBranchMergeRequests(const QByteArray& output);
QStringList mergeRequestPipelinesArguments(int number);
/// 只看最近的管線，算成一項檢查 / Only the latest pipeline, counted as one check.
CheckCounts parsePipelineState(const QByteArray& output);
QStringList mergeRequestViewArguments(int number);
/// 增減行數不在回應裡，設為 -1 / The added and removed line counts are not in the answer and are set to -1.
std::optional<MergeRequestDetails> parseMergeRequestDetails(const QByteArray& output);

QStringList mergeRequestNotesArguments(int number);
/// 系統紀錄只留下核准與要求修改，其他（改標籤、推送…）略過
/// Of the system notes only approvals and change requests are kept; label changes, pushes and so on are left out.
QList<PullRequestComment> parseMergeRequestNotes(const QByteArray& output);

QStringList pipelineJobsArguments(const PipelineRef& pipeline);
QList<PullRequestCheck> parsePipelineJobs(const QByteArray& output);

QStringList mergeRequestDiffArguments(int number);
QStringList mergeRequestCheckoutArguments(int number);

/// 建立用的內容由標準輸入傳入；輸入不合法時是空的 / The body for creating goes in on standard input; empty for invalid input.
QStringList mergeRequestCreateArguments();
QByteArray mergeRequestCreateBody(const PullRequestDraft& draft, const QString& description);
/// 建立後回應裡的網址 / The URL in the answer to creating one.
QString createdMergeRequestUrl(const QByteArray& output);

GhFailure classifyGlabFailure(const QString& errorText);

}  // namespace je
