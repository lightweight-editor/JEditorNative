#pragma once

#include "core/PullRequestFeedback.h"

#include <QString>
#include <QWidget>

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTimer;
class QTreeWidget;
class QUrl;

namespace je {

/// Pull Requests 視窗裡的清單 / A list in the Pull Requests window.
QTreeWidget* pullRequestTree(QWidget* parent, const QStringList& headers, const char* name);
/// 只開 http 與 https 連結：Pull Request 的內容來自別人，file: 或其他協定不該被點開
/// Only http and https links open: a pull request's text comes from others, so file: and other schemes never do.
void openWebLink(const QUrl& url);

/// 檢查的清單；選一個失敗的就在下面看它的紀錄，再交給代理
/// The checks. Selecting a failed one shows its log below, from where it can go to an agent.
class PullRequestChecksView final : public QWidget {
    Q_OBJECT

public:
    explicit PullRequestChecksView(QWidget* parent);

    void setChecks(const QList<PullRequestCheck>& checks);
    void showLog(qint64 job, const QString& log);
    /// 沒有紀錄可看的原因 / Why there is no log to see.
    void showNote(const QString& text);

signals:
    /// 要讀這個工作的紀錄 / The log of this job is wanted.
    void logWanted(const je::PullRequestCheck& check);
    void sendRequested(const QString& check, const QString& log);

protected:
    void showEvent(QShowEvent* event) override;

private:
    const PullRequestCheck* current() const;
    void checkChanged();
    void send();

    QList<PullRequestCheck> checks_;
    /// log_ 裡是哪個工作的紀錄 / The job whose log is in log_.
    qint64 loaded_ = 0;
    qint64 asked_ = 0;
    QTreeWidget* list_;
    QLabel* note_;
    QPlainTextEdit* log_;
    QPushButton* open_;
    QPushButton* send_;
    QTimer* timer_;
};

/// 寫在某幾行上的意見。下面顯示的就是會交給代理的文字，讓使用者先看過別人寫了什麼
/// The comments on lines. The text below is exactly what would go to an agent, so the user first sees what others wrote.
class PullRequestThreadsView final : public QWidget {
    Q_OBJECT

public:
    explicit PullRequestThreadsView(QWidget* parent);

    void setThreads(const PullRequest& request, const QString& number, const QList<ReviewThread>& threads);
    /// 差異來了就換算還沒有位置的意見，選取的項目不動 / Places the comments that still wait for the diff; the selection stays.
    void placeOldLines(const QString& diff, const QString& head);
    void showNote(const QString& text);
    int openCount() const;

signals:
    void sendRequested(const QString& text);
    /// 要在審查視窗裡看這些意見 / These comments are to appear in the review window.
    void reviewRequested(const QList<je::ReviewThread>& threads);

private:
    QList<ReviewThread> selected() const;
    void selectionChanged();

    PullRequest request_;
    QString number_;
    QList<ReviewThread> threads_;
    QTreeWidget* list_;
    QLabel* note_;
    QPlainTextEdit* text_;
    QPushButton* review_;
    QPushButton* send_;
};

}  // namespace je
