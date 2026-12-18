#include "core/IssueTasks.h"

#include "core/WorkContexts.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace je {

namespace {

constexpr qsizetype kMaxTitleChars = 500;

}  // namespace

QStringList githubIssueArguments() {
    return {QStringLiteral("issue"), QStringLiteral("list"),  QStringLiteral("--assignee"), QStringLiteral("@me"),
            QStringLiteral("--state"), QStringLiteral("open"), QStringLiteral("--limit"),    QString::number(kMaxIssueTasks),
            QStringLiteral("--json"),  QStringLiteral("number,title,url")};
}

std::optional<QList<IssueTask>> parseGitHubIssues(const QByteArray& output) {
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(output, &error);
    if (output.size() > kMaxIssueOutput || error.error != QJsonParseError::NoError || !document.isArray()) {
        return {};
    }
    QList<IssueTask> tasks;
    for (const auto& value : document.array()) {
        const QJsonObject object = value.toObject();
        const int number = object.value("number").toInt();
        const QString title = object.value("title").toString();
        const QString url = object.value("url").toString();
        if (!value.isObject() || number <= 0 || title.size() > kMaxTitleChars || !url.startsWith(QLatin1String("https://"))) {
            return {};
        }
        if (tasks.size() < kMaxIssueTasks) {
            tasks.append({number, title.simplified(), url});
        }
    }
    return tasks;
}

QString taskContextName(const IssueTask& task) {
    return QStringLiteral("#%1 %2").arg(task.number).arg(task.title).left(kMaxContextName).trimmed();
}

}  // namespace je
