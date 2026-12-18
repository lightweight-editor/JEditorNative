#include "core/IssueTasks.h"

#include "core/WorkContexts.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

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
    return QStringLiteral("#%1 %2").arg(task.number).arg(task.title).left(kMaxContextName).trimmed();
}

}  // namespace je
