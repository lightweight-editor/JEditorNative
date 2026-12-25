#pragma once

#include "core/IssueTasks.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>

#include <functional>
#include <optional>

class QWidget;

namespace je {

class DockerRunner;

/// 列出與讀取議題：設定了 Jira 或 YouTrack 就問它，否則用 gh（GitHub）或 glab（GitLab）。
/// 登入與權杖完全交給 gh 和 glab；議題系統的權杖來自環境變數，或這次啟動時輸入、只留在記憶體。
/// Lists and reads issues, from Jira or YouTrack when one is set up and otherwise through gh (GitHub) or glab (GitLab). Signing in is left to gh
/// and glab. A tracker's token comes from the environment, or is typed once and stays in memory.
class IssueBrowser final : public QObject {
    Q_OBJECT

public:
    explicit IssueBrowser(QWidget* window);

    void setProjectRoot(const QString& root);
    /// 沒有議題時不呼叫 then，而是說明原因 / Without any issue it says why instead of calling then.
    void list(IssueScope scope, std::function<void(const QList<IssueTask>&)> then);
    /// 剛列出的議題的內文；讀不到時是空的 / The text of an issue that was just listed, empty when it cannot be read.
    void read(const IssueTask& task, std::function<void(const QString& body)> then);
    /// 設定議題系統的對話框；權杖不存 / The dialog that sets a tracker up. The token is never saved.
    void configure();

signals:
    void message(const QString& text);

private:
    /// 上次回答的是誰 / Who answered last.
    struct Source {
        IssueClient client;
        std::optional<IssueTracker> tracker;
        QString curl;
    };
    using Listed = std::function<void(const QList<IssueTask>&)>;

    void askClients(QList<IssueClient> clients, IssueScope scope, const Listed& then);
    void askTracker(const IssueTracker& tracker, const QString& curl, const Listed& then);
    /// 把權杖放進子行程的環境；沒有就問一次 / Puts the token into the child's environment, asking once when there is none.
    bool authorize(const IssueTracker& tracker);
    void answer(const QList<IssueTask>& tasks, const Listed& then);

    QWidget* window_;
    DockerRunner* runner_;
    QString root_;
    Source source_;
    QHash<QString, QString> tokens_;
};

}  // namespace je
