#include "core/IssueTasks.h"

#include "core/WorkContexts.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

namespace je {

namespace {

constexpr qsizetype kMaxTitleChars = 500;

// gh 與 glab 都輸出物件陣列，只是編號與網址的欄位名稱不同
// gh and glab both print an array of objects; only the number and URL field names differ.
std::optional<QList<IssueTask>> parseIssues(const QByteArray& output, const char* numberKey, const char* urlKey) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(output, &error);
    if (output.size() > kMaxIssueOutput || error.error != QJsonParseError::NoError || !document.isArray()) {
        return {};
    }
    QList<IssueTask> tasks;
    for (const auto& value : document.array()) {
        const QJsonObject object = value.toObject();
        const int number = object.value(QLatin1String(numberKey)).toInt();
        const QString title = object.value("title").toString();
        const QString url = object.value(QLatin1String(urlKey)).toString();
        if (!value.isObject() || number <= 0 || title.size() > kMaxTitleChars || !url.startsWith(QLatin1String("https://"))) {
            return {};
        }
        if (tasks.size() < kMaxIssueTasks) {
            tasks.append({number, title.simplified(), url});
        }
    }
    return tasks;
}

}  // namespace

QStringList githubIssueArguments() {
    return {QStringLiteral("issue"), QStringLiteral("list"),  QStringLiteral("--assignee"), QStringLiteral("@me"),
            QStringLiteral("--state"), QStringLiteral("open"), QStringLiteral("--limit"),    QString::number(kMaxIssueTasks),
            QStringLiteral("--json"),  QStringLiteral("number,title,url")};
}

std::optional<QList<IssueTask>> parseGitHubIssues(const QByteArray& output) {
    return parseIssues(output, "number", "url");
}

QStringList gitlabIssueArguments() {
    return {QStringLiteral("issue"), QStringLiteral("list"), QStringLiteral("--assignee=@me"), QStringLiteral("--per-page"),
            QString::number(kMaxIssueTasks), QStringLiteral("--output"), QStringLiteral("json")};
}

std::optional<QList<IssueTask>> parseGitLabIssues(const QByteArray& output) {
    return parseIssues(output, "iid", "web_url");
}

QString taskContextName(const IssueTask& task) {
    const QString id = task.key.isEmpty() ? QStringLiteral("#%1").arg(task.number) : task.key;
    return (id + u' ' + task.title).left(kMaxContextName).trimmed();
}

bool validTrackerUrl(const QString& url) {
    const QUrl parsed(url, QUrl::StrictMode);
    const bool local = parsed.host() == QLatin1String("localhost") || parsed.host() == QLatin1String("127.0.0.1");
    return parsed.isValid() && !parsed.host().isEmpty() && parsed.userInfo().isEmpty() && !parsed.hasQuery()
           && !parsed.hasFragment() && (parsed.scheme() == QLatin1String("https") || (parsed.scheme() == QLatin1String("http") && local));
}

QStringList trackerCurlArguments(const IssueTracker& tracker) {
    if (!validTrackerUrl(tracker.url)) {
        return {};
    }
    const QString base = tracker.url.endsWith(u'/') ? tracker.url.chopped(1) : tracker.url;
    QUrl endpoint;
    QUrlQuery query;
    if (tracker.kind == IssueTracker::Kind::Jira) {
        endpoint = QUrl(base + QStringLiteral("/rest/api/3/search/jql"));
        query.addQueryItem(QStringLiteral("jql"), QStringLiteral("assignee = currentUser() AND statusCategory != Done ORDER BY updated DESC"));
        query.addQueryItem(QStringLiteral("fields"), QStringLiteral("summary"));
        query.addQueryItem(QStringLiteral("maxResults"), QString::number(kMaxIssueTasks));
    } else {
        endpoint = QUrl(base + QStringLiteral("/api/issues"));
        query.addQueryItem(QStringLiteral("query"), QStringLiteral("for: me #Unresolved"));
        query.addQueryItem(QStringLiteral("fields"), QStringLiteral("idReadable,summary"));
        query.addQueryItem(QStringLiteral("$top"), QString::number(kMaxIssueTasks));
    }
    endpoint.setQuery(query);
    const QString token = QStringLiteral("{{%1}}").arg(QLatin1String(kTrackerTokenVariable));
    QStringList arguments{QStringLiteral("--silent"), QStringLiteral("--show-error"), QStringLiteral("--fail-with-body"),
                          QStringLiteral("--variable"), QStringLiteral("%") + QLatin1String(kTrackerTokenVariable),
                          QStringLiteral("--header"), QStringLiteral("Accept: application/json")};
    if (tracker.kind == IssueTracker::Kind::Jira && !tracker.user.isEmpty()) {
        arguments << QStringLiteral("--variable") << QStringLiteral("%") + QLatin1String(kTrackerUserVariable)
                  << QStringLiteral("--expand-user") << QStringLiteral("{{%1}}:").arg(QLatin1String(kTrackerUserVariable)) + token;
    } else {
        arguments << QStringLiteral("--expand-header") << QStringLiteral("Authorization: Bearer ") + token;
    }
    return arguments << endpoint.toString(QUrl::FullyEncoded);
}

std::optional<QList<IssueTask>> parseTrackerIssues(const IssueTracker& tracker, const QByteArray& output) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(output, &error);
    if (output.size() > kMaxIssueOutput || error.error != QJsonParseError::NoError) {
        return {};
    }
    const bool jira = tracker.kind == IssueTracker::Kind::Jira;
    const QJsonArray items = jira ? document.object().value("issues").toArray() : document.array();
    if ((jira && !document.object().value("issues").isArray()) || (!jira && !document.isArray())) {
        return {};
    }
    const QString base = tracker.url.endsWith(u'/') ? tracker.url.chopped(1) : tracker.url;
    QList<IssueTask> tasks;
    for (const auto& value : items) {
        const QJsonObject object = value.toObject();
        const QString key = object.value(jira ? "key" : "idReadable").toString();
        const QString title = jira ? object.value("fields").toObject().value("summary").toString() : object.value("summary").toString();
        if (key.isEmpty() || key.size() > kMaxTitleChars || title.size() > kMaxTitleChars) {
            return {};
        }
        if (tasks.size() < kMaxIssueTasks) {
            tasks.append({0, title.simplified(), base + (jira ? QStringLiteral("/browse/") : QStringLiteral("/issue/")) + key, key});
        }
    }
    return tasks;
}

}  // namespace je
