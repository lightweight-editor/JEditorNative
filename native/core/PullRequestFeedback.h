#pragma once

#include "core/PullRequests.h"
#include "core/ReviewComments.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

// Pull Request 上等著處理的事：失敗檢查的紀錄，和寫在某幾行上的意見。這些文字都是別人寫的，交給代理之前使用者會先看到同一份內容。
// What waits on a pull request: the logs of failed checks and the comments on lines. Others wrote all of this text, and the user sees
// exactly the same text before it goes to an agent.

inline constexpr qsizetype kMaxJobLog = 1024 * 1024;
/// 一次問多少串，兩家的上限都是 100 / How many conversations to ask for at a time. Both services allow at most 100.
inline constexpr int kReviewThreadsPerPage = 100;
/// 再多就停下來，並說明沒有全部列出 / Stops there and says that not all are listed.
inline constexpr int kMaxReviewThreadPages = 20;

/// 拿掉看不見的字元與控制碼，畫面上看到的就是會交出去的
/// Removes invisible characters and control codes, so that what is on screen is what will be handed over.
QString textFromOthers(const QString& text);

/// 只有失敗步驟的紀錄；整次執行都結束才讀得到 / The log of the failed steps only, there once the whole run has finished.
QStringList failedLogArguments(qint64 job);
/// 一個工作的完整紀錄，那個工作結束就讀得到 / The whole log of one job, there as soon as that job has finished.
QStringList jobLogArguments(const PullRequest& request, qint64 job);
/// GitLab 的工作紀錄 / The log of a GitLab job.
QStringList jobTraceArguments(const PullRequestCheck& check);
/// 拿掉時間、顏色與標記，並標出步驟；兩家的紀錄都認得。很長時只留結尾
/// Removes times, colours and markers and names the steps, for the logs of both forges. Only the end of a long log is kept.
QString readJobLog(const QByteArray& log);
/// 說出工作失敗的那一行，從 0 開始；之後只剩收尾的步驟。沒有這種行時是最後一行
/// The line that says the job failed, from 0; only clean-up steps come after it. The last line when nothing says so.
int failureLine(const QString& log);
/// 給代理的部分：前面提到錯誤的行，加上最後的部分 / The part for an agent: the earlier lines that mention an error, and the end.
QString failureExcerpt(const QString& log);
/// number 是 #12 或 !12 / number is #12 or !12.
QString failedCheckText(const PullRequest& request, const QString& number, const QString& check, const QString& log);

/// 寫在同一個地方的一串意見 / One conversation about a place in the code.
struct ReviewThread {
    QString path;
    int line = 0;  ///< 從 1 開始；0 表示整個檔案 / From 1; 0 for the whole file.
    int lines = 1;
    /// 那幾行的內容；GitLab 沒有提供 / The content of these lines; GitLab does not give it.
    QString code;
    bool deletedLine = false;
    /// 程式碼之後又改過，行號是當時的 / The code was changed since, and the line is the one of that time.
    bool outdated = false;
    bool resolved = false;
    QString url;
    QList<PullRequestComment> comments;
    /// GitLab 只說了舊檔案的行號時，等差異來了再換算 / GitLab gave only lines of the old file, which wait for the diff to be placed.
    int oldLine = 0;
    int oldLines = 1;
    QString version;  ///< 這些行號所屬的 commit / The commit that these line numbers belong to.

    bool operator==(const ReviewThread&) const = default;
};

/// 一頁的意見；還有下一頁時 more 為真，GitHub 用 cursor 接著問，GitLab 用頁碼
/// One page of conversations. When more is true another page follows: GitHub goes on from the cursor, GitLab by page number.
struct ReviewThreadPage {
    QList<ReviewThread> threads;
    bool more = false;
    QString cursor;
};

QStringList reviewThreadsArguments(const PullRequest& request, const QString& cursor = {});
std::optional<ReviewThreadPage> parseReviewThreads(const QByteArray& output);
QStringList mergeRequestDiscussionsArguments(int number, int page = 1);
/// head 是請求目前的 commit，寫在別的版本上的意見會標成過時 / head is the request's current commit; comments on another version are outdated.
std::optional<ReviewThreadPage> parseDiscussions(const QByteArray& output, const QString& requestUrl, const QString& head = {});
/// 用同一版的差異找出只有舊行號的意見在新檔案的哪裡；版本不同時不猜。有意見因此換了位置時為真
/// Finds the place in the new file of comments that only have an old line, from the diff of the same version; nothing is guessed for another
/// version. True when a comment was placed.
bool placeOldLines(QList<ReviewThread>& threads, const QString& diff, const QString& head);

/// 例如 a.py:12-18；整個檔案的意見只有路徑 / For example a.py:12-18, and only the path for a comment on the whole file.
QString threadPlace(const ReviewThread& thread);
/// 在畫面上看到、也會交出去的一串 / One conversation as it is shown and handed over.
QString threadText(const ReviewThread& thread);
QString threadsText(const PullRequest& request, const QString& number, const QList<ReviewThread>& threads);
/// 放進審查視窗，和自己寫的意見一起處理 / For the review window, to be dealt with together with the user's own comments.
QList<ReviewComment> toReviewComments(const QList<ReviewThread>& threads);

}  // namespace je
