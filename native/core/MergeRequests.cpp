#include "core/MergeRequests.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

#include <algorithm>

namespace je {

namespace {

constexpr qsizetype kMaxTitleChars = 1000;
constexpr qsizetype kMaxBodyChars = 200000;
constexpr qsizetype kMaxNameChars = 255;
/// GitLab 每頁的上限 / GitLab's page limit.
constexpr int kPageSize = 100;
constexpr int kUnknownLineCount = -1;
const QString kProject = QStringLiteral("projects/:fullpath");

QString text(const QJsonObject& object, const char* key, qsizetype limit) {
    return object.value(QLatin1String(key)).toString().left(limit);
}

QString username(const QJsonObject& object) {
    return text(object.value(QLatin1String("author")).toObject(), "username", kMaxNameChars);
}

// 自架的 GitLab 可能只有 http / A self-hosted GitLab may serve http only.
QString webLink(const QJsonObject& object) {
    const QString link = object.value(QLatin1String("web_url")).toString();
    return link.startsWith(QLatin1String("https://")) || link.startsWith(QLatin1String("http://")) ? link : QString();
}

std::optional<QJsonDocument> readJson(const QByteArray& output) {
    QJsonParseError error;
    QJsonDocument document = QJsonDocument::fromJson(output, &error);
    if (output.size() > kMaxPullRequestOutput || error.error != QJsonParseError::NoError) {
        return std::nullopt;
    }
    return document;
}

QString stateOf(const QString& state) {
    if (state == QLatin1String("merged")) {
        return QStringLiteral("MERGED");
    }
    return state == QLatin1String("closed") ? QStringLiteral("CLOSED") : QStringLiteral("OPEN");
}

QString reviewOf(const QString& mergeStatus) {
    if (mergeStatus == QLatin1String("not_approved")) {
        return QStringLiteral("REVIEW_REQUIRED");
    }
    return mergeStatus == QLatin1String("requested_changes") ? QStringLiteral("CHANGES_REQUESTED") : QString();
}

std::optional<PullRequest> readSummary(const QJsonValue& value) {
    const QJsonObject object = value.toObject();
    PullRequest request;
    request.number = object.value(QLatin1String("iid")).toInt();
    request.url = webLink(object);
    if (request.number <= 0 || request.url.isEmpty()) {
        return std::nullopt;
    }
    request.title = text(object, "title", kMaxTitleChars).simplified();
    request.author = username(object);
    request.headRef = text(object, "source_branch", kMaxNameChars);
    request.baseRef = text(object, "target_branch", kMaxNameChars);
    request.draft = object.value(QLatin1String("draft")).toBool();
    request.state = stateOf(text(object, "state", kMaxNameChars));
    if (request.state == QLatin1String("OPEN")) {
        request.reviewDecision = reviewOf(text(object, "detailed_merge_status", kMaxNameChars));
    }
    request.updated = QDateTime::fromString(object.value(QLatin1String("updated_at")).toString(), Qt::ISODate);
    return request;
}

CheckOutcome outcomeOf(const QString& status) {
    if (status == QLatin1String("success")) {
        return CheckOutcome::Passed;
    }
    if (status == QLatin1String("failed") || status == QLatin1String("canceled")) {
        return CheckOutcome::Failed;
    }
    // 等人按下的工作不會自己跑完，不算等待中 / A manual job never finishes by itself, so it does not count as pending.
    return status == QLatin1String("skipped") || status == QLatin1String("manual") ? CheckOutcome::Skipped : CheckOutcome::Pending;
}

// https://host/…、ssh://git@host:22/… 或 git@host:… / https://host/…, ssh://git@host:22/… or git@host:…
QString hostOf(const QString& url) {
    if (url.contains(QLatin1String("://"))) {
        return QUrl(url).host().toLower();
    }
    const QString address = url.section(u':', 0, 0);
    return url.contains(u':') ? address.section(u'@', -1).toLower() : QString();
}

QStringList api(const QString& endpoint) {
    return {QStringLiteral("api"), endpoint};
}

}  // namespace

std::optional<Forge> forgeOfRemotes(const QByteArray& remotes) {
    std::optional<Forge> found;
    for (const QByteArray& line : remotes.split('\n')) {
        const QString row = QString::fromUtf8(line);
        const QString host = hostOf(row.section(u'\t', 1).section(u' ', 0, 0));
        std::optional<Forge> forge;
        if (host.contains(QLatin1String("github"))) {
            forge = Forge::GitHub;
        } else if (host.contains(QLatin1String("gitlab"))) {
            forge = Forge::GitLab;
        }
        if (forge && row.startsWith(QLatin1String("origin\t"))) {
            return forge;
        }
        found = found ? found : forge;
    }
    return found;
}

QStringList mergeRequestListArguments(PullRequestState state, PullRequestScope scope) {
    const char* states[] = {"opened", "closed", "merged", "all"};
    const char* scopes[] = {"all", "created_by_me", "reviews_for_me"};
    return api(QStringLiteral("%1/merge_requests?state=%2&scope=%3&order_by=updated_at&sort=desc&per_page=%4")
                   .arg(kProject, QLatin1String(states[static_cast<int>(state)]), QLatin1String(scopes[static_cast<int>(scope)]))
                   .arg(kPageSize));
}

std::optional<QList<PullRequest>> parseMergeRequests(const QByteArray& output) {
    const auto document = readJson(output);
    if (!document || !document->isArray()) {
        return std::nullopt;
    }
    QList<PullRequest> requests;
    for (const auto& value : document->array()) {
        const auto request = readSummary(value);
        if (!request) {
            return std::nullopt;
        }
        if (requests.size() < kMaxPullRequests) {
            requests.append(*request);
        }
    }
    return requests;
}

QStringList branchMergeRequestsArguments(const QString& branch) {
    constexpr int kBranchRequests = 10;
    // 一次填完：編碼後的名稱裡有 %2F，分次填會被當成下一個空格 / Filled in at once, for an encoded name has %2F in it, which a second arg() would take for a place to fill.
    return !validBranchName(branch) ? QStringList()
                                    : api(QStringLiteral("%1/merge_requests?state=all&source_branch=%2&per_page=%3")
                                              .arg(kProject, QString::fromLatin1(QUrl::toPercentEncoding(branch)), QString::number(kBranchRequests)));
}

QList<BranchRequest> parseBranchMergeRequests(const QByteArray& output) {
    const auto document = readJson(output);
    QList<BranchRequest> requests;
    for (const auto& value : document ? document->array() : QJsonArray()) {
        const QJsonObject object = value.toObject();
        const BranchRequest request{object.value(QLatin1String("iid")).toInt(), stateOf(text(object, "state", kMaxNameChars)), text(object, "sha", kMaxNameChars), webLink(object),
                                    object.value(QLatin1String("source_project_id")).toInteger() != object.value(QLatin1String("target_project_id")).toInteger(), {}};
        if (request.number > 0 && isCommitId(request.commit)) {
            requests.append(request);
        }
    }
    return requests;
}

QStringList mergeRequestPipelinesArguments(int number) {
    return api(QStringLiteral("%1/merge_requests/%2/pipelines?per_page=1").arg(kProject).arg(number));
}

CheckCounts parsePipelineState(const QByteArray& output) {
    const auto document = readJson(output);
    const QJsonArray pipelines = document ? document->array() : QJsonArray();
    return pipelines.isEmpty() ? CheckCounts() : countChecks({{{}, outcomeOf(text(pipelines.first().toObject(), "status", kMaxNameChars)), {}}});
}

QStringList mergeRequestViewArguments(int number) {
    return api(QStringLiteral("%1/merge_requests/%2").arg(kProject).arg(number));
}

std::optional<MergeRequestDetails> parseMergeRequestDetails(const QByteArray& output) {
    const auto document = readJson(output);
    const auto summary = document ? readSummary(document->object()) : std::nullopt;
    if (!summary) {
        return std::nullopt;
    }
    const QJsonObject object = document->object();
    MergeRequestDetails result;
    result.details.summary = *summary;
    result.details.body = text(object, "description", kMaxBodyChars);
    result.details.head = text(object, "sha", kMaxNameChars);
    result.details.additions = kUnknownLineCount;
    result.details.deletions = kUnknownLineCount;
    const QJsonObject pipeline = object.value(QLatin1String("head_pipeline")).toObject();
    result.pipeline = {pipeline.value(QLatin1String("id")).toInteger(), pipeline.value(QLatin1String("project_id")).toInteger()};
    return result;
}

QStringList mergeRequestNotesArguments(int number) {
    return api(QStringLiteral("%1/merge_requests/%2/notes?order_by=created_at&sort=desc&per_page=%3").arg(kProject).arg(number).arg(kPageSize));
}

QList<PullRequestComment> parseMergeRequestNotes(const QByteArray& output) {
    const auto document = readJson(output);
    QList<PullRequestComment> comments;
    for (const auto& value : document ? document->array() : QJsonArray()) {
        const QJsonObject note = value.toObject();
        PullRequestComment comment{username(note), text(note, "body", kMaxBodyChars), {},
                                   QDateTime::fromString(note.value(QLatin1String("created_at")).toString(), Qt::ISODate)};
        if (note.value(QLatin1String("system")).toBool()) {
            const bool approved = comment.body.startsWith(QLatin1String("approved this merge request"));
            if (!approved && !comment.body.startsWith(QLatin1String("requested changes"))) {
                continue;
            }
            comment.reviewState = approved ? QStringLiteral("APPROVED") : QStringLiteral("CHANGES_REQUESTED");
            comment.body.clear();
        }
        comments.append(comment);
    }
    std::stable_sort(comments.begin(), comments.end(),
                     [](const PullRequestComment& a, const PullRequestComment& b) { return a.created < b.created; });
    return comments;
}

// 從分叉送來的合併請求，管線在分叉的專案裡 / A merge request from a fork has its pipeline in the fork's project.
QStringList pipelineJobsArguments(const PipelineRef& pipeline) {
    const QString project = pipeline.project > 0 ? QStringLiteral("projects/%1").arg(pipeline.project) : kProject;
    return api(QStringLiteral("%1/pipelines/%2/jobs?per_page=%3").arg(project).arg(pipeline.id).arg(kPageSize));
}

QList<PullRequestCheck> parsePipelineJobs(const QByteArray& output) {
    const auto document = readJson(output);
    QList<PullRequestCheck> checks;
    for (const auto& value : document ? document->array() : QJsonArray()) {
        const QJsonObject job = value.toObject();
        const QString stage = text(job, "stage", kMaxNameChars);
        const QString name = text(job, "name", kMaxNameChars);
        if (!name.isEmpty()) {
            checks.append({stage.isEmpty() ? name : stage + QStringLiteral(" / ") + name, outcomeOf(text(job, "status", kMaxNameChars)),
                           webLink(job), job.value(QLatin1String("id")).toInteger(),
                           job.value(QLatin1String("pipeline")).toObject().value(QLatin1String("project_id")).toInteger()});
        }
    }
    // API 從最新的工作排起，畫面照執行順序 / The API lists the newest job first; the view follows the order they ran in.
    std::reverse(checks.begin(), checks.end());
    return checks;
}

// --raw 才是 git 格式的差異 / Only --raw gives a diff in git's format.
QStringList mergeRequestDiffArguments(int number) {
    return {QStringLiteral("mr"), QStringLiteral("diff"), QString::number(number), QStringLiteral("--raw"), QStringLiteral("--color=never")};
}

QStringList mergeRequestCheckoutArguments(int number) {
    return {QStringLiteral("mr"), QStringLiteral("checkout"), QString::number(number)};
}

QStringList mergeRequestCreateArguments() {
    return api(kProject + QStringLiteral("/merge_requests"))
           + QStringList{QStringLiteral("--method"), QStringLiteral("POST"), QStringLiteral("--header"),
                         QStringLiteral("Content-Type: application/json"), QStringLiteral("--input"), QStringLiteral("-")};
}

QByteArray mergeRequestCreateBody(const PullRequestDraft& draft, const QString& description) {
    const QString title = draft.title.simplified();
    if (!validBranchName(draft.base) || !validBranchName(draft.head) || title.isEmpty() || title.size() > kMaxTitleChars) {
        return {};
    }
    // GitLab 以標題開頭的「Draft:」表示草稿 / GitLab marks a draft by a title starting with "Draft:".
    const QString prefix = draft.draft && !title.startsWith(QLatin1String("Draft:")) ? QStringLiteral("Draft: ") : QString();
    return QJsonDocument(QJsonObject{{"source_branch", draft.head}, {"target_branch", draft.base}, {"title", prefix + title},
                                     {"description", description}})
        .toJson(QJsonDocument::Compact);
}

QString createdMergeRequestUrl(const QByteArray& output) {
    const auto document = readJson(output);
    return document ? webLink(document->object()) : QString();
}

GhFailure classifyGlabFailure(const QString& errorText) {
    const QString message = errorText.toLower();
    // 「不認得的主機」的訊息裡也提到 glab auth login，所以先判斷它 / The "unknown host" message also mentions glab auth login,
    // so it is checked first.
    for (const char* marker : {"no git remotes", "none of the git remotes", "not a git repository"}) {
        if (message.contains(QLatin1String(marker))) {
            return GhFailure::NoGitHubRemote;
        }
    }
    for (const char* marker : {"glab auth login", "401", "unauthorized", "not authenticated"}) {
        if (message.contains(QLatin1String(marker))) {
            return GhFailure::NotSignedIn;
        }
    }
    return GhFailure::Other;
}

}  // namespace je
