#include "core/IssueTasks.h"

#include "core/PullRequestFeedback.h"
#include "core/ReviewComments.h"
#include "core/WorkContexts.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

namespace je {

namespace {

constexpr qsizetype kMaxTitleChars = 500;
/// 資料夾也用這個名稱，太長的路徑在 Windows 上有些工具打不開 / The folder gets this name too, and on Windows some tools cannot open a long path.
constexpr qsizetype kMaxIssueBranch = 48;
/// 留一些給使用者自己補充 / Leaves some room for what the user adds.
constexpr qsizetype kMaxIssueBody = 8000;

/// 各種語言的文字與數字以外的 / Whatever is no letter or digit of any language.
const QRegularExpression& notInAName() {
    static const QRegularExpression expression(QStringLiteral("[^\\p{L}\\p{N}]+"), QRegularExpression::UseUnicodePropertiesOption);
    return expression;
}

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

QString baseOf(const IssueTracker& tracker) {
    return tracker.url.endsWith(u'/') ? tracker.url.chopped(1) : tracker.url;
}

/// 權杖只經環境變數，命令列上看不到 / The token travels in the environment only, so the command line does not show it.
QStringList authorizedCurl(const IssueTracker& tracker, const QUrl& endpoint) {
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

}  // namespace

QStringList githubIssueArguments(IssueScope scope) {
    return QStringList{QStringLiteral("issue"), QStringLiteral("list")}
           + (scope == IssueScope::Mine ? QStringList{QStringLiteral("--assignee"), QStringLiteral("@me")} : QStringList())
           + QStringList{QStringLiteral("--state"), QStringLiteral("open"), QStringLiteral("--limit"), QString::number(kMaxIssueTasks),
                         QStringLiteral("--json"), QStringLiteral("number,title,url")};
}

std::optional<QList<IssueTask>> parseGitHubIssues(const QByteArray& output) {
    return parseIssues(output, "number", "url");
}

QStringList gitlabIssueArguments(IssueScope scope) {
    return QStringList{QStringLiteral("issue"), QStringLiteral("list")} + (scope == IssueScope::Mine ? QStringList{QStringLiteral("--assignee=@me")} : QStringList())
           + QStringList{QStringLiteral("--per-page"), QString::number(kMaxIssueTasks), QStringLiteral("--output"), QStringLiteral("json")};
}

std::optional<QList<IssueTask>> parseGitLabIssues(const QByteArray& output) {
    return parseIssues(output, "iid", "web_url");
}

QStringList issueBodyArguments(const IssueClient& client, int number) {
    return client.gitlab ? QStringList{QStringLiteral("api"), QStringLiteral("projects/:fullpath/issues/%1").arg(number)}
                         : QStringList{QStringLiteral("issue"), QStringLiteral("view"), QString::number(number), QStringLiteral("--json"), QStringLiteral("body")};
}

std::optional<QString> parseIssueBody(const QByteArray& output) {
    const QJsonDocument document = QJsonDocument::fromJson(output);
    if (output.size() > kMaxIssueOutput || !document.isObject()) {
        return {};
    }
    const QJsonObject object = document.object();
    return object.contains(QLatin1String("body")) ? object.value(QLatin1String("body")).toString() : object.value(QLatin1String("description")).toString();
}

std::optional<QString> parseTrackerBody(const IssueTracker& tracker, const QByteArray& output) {
    const QJsonDocument document = QJsonDocument::fromJson(output);
    if (output.size() > kMaxIssueOutput || !document.isObject()) {
        return {};
    }
    const QJsonObject object = document.object();
    return (tracker.kind == IssueTracker::Kind::Jira ? object.value(QLatin1String("fields")).toObject() : object).value(QLatin1String("description")).toString();
}

QString issueBranch(const IssueTask& task) {
    QString name = task.key.isEmpty() ? QString::number(task.number) : task.key.toLower();
    const QStringList words = task.title.toLower().split(notInAName(), Qt::SkipEmptyParts);
    for (const QString& word : words) {
        if (name.size() + 1 + word.size() > kMaxIssueBranch) {
            // 中文或日文的標題常常整句是一個詞 / A Chinese or Japanese title is often one word from end to end.
            if (&word == &words.constFirst()) {
                const QString part = word.left(kMaxIssueBranch - name.size() - 1);
                name += u'-' + (part.back().isHighSurrogate() ? part.chopped(1) : part);
            }
            break;
        }
        name += u'-' + word;
    }
    return name;
}

QString issuePrompt(const IssueTask& task, const QString& body) {
    const auto tr = [](const char* text) { return QCoreApplication::translate("IssueTasks", text); };
    static const QRegularExpression hidden(QStringLiteral("<!--.*?(?:-->|\\z)"), QRegularExpression::DotMatchesEverythingOption);
    QString prompt = tr("Work on this issue: %1").arg(textFromOthers(taskContextName(task)).simplified()) + u'\n' + task.url + u'\n';
    // 網頁上看不到的註解多半是範本的說明 / Comments that the web page does not show are mostly a template's instructions.
    const QString text = textFromOthers(QString(body).remove(hidden)).trimmed();
    if (!text.isEmpty()) {
        prompt += u'\n' + othersWroteThis() + QStringLiteral("\n\n") + text.left(kMaxIssueBody).trimmed() + u'\n';
    }
    return text.size() > kMaxIssueBody ? prompt + QStringLiteral("…\n") + tr("The issue is longer. Read the rest at its link.") + u'\n' : prompt;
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
    const QString base = baseOf(tracker);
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
    return authorizedCurl(tracker, endpoint);
}

QStringList trackerIssueArguments(const IssueTracker& tracker, const QString& key) {
    static const QRegularExpression valid(QStringLiteral("\\A[A-Za-z][A-Za-z0-9_]*-[0-9]+\\z"));
    if (!validTrackerUrl(tracker.url) || !valid.match(key).hasMatch()) {
        return {};
    }
    // Jira 的第 3 版以 JSON 文件回傳內文，第 2 版是純文字 / Version 3 of Jira returns the text as a JSON document, version 2 as plain text.
    const bool jira = tracker.kind == IssueTracker::Kind::Jira;
    return authorizedCurl(tracker, QUrl(baseOf(tracker) + (jira ? QStringLiteral("/rest/api/2/issue/") : QStringLiteral("/api/issues/")) + key + QStringLiteral("?fields=description")));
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
    const QString base = baseOf(tracker);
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
