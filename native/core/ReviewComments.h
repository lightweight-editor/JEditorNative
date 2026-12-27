#pragma once

#include "core/Checkpoints.h"

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>
#include <optional>

namespace je {

class ReviewCommentFile;

/// 審查時寫在某一行的意見。代理處理後會附上說明，並留下寫意見當時的樹，好看出之後改了什麼。
/// A comment written on a line during a review. Once an agent has dealt with it, it carries a note, and the tree of the moment it
/// was written shows what has changed since.
struct ReviewComment {
    int id = 0;
    /// 相對於倉庫根目錄 / Relative to the repository root.
    QString path;
    int line = 0;  ///< 從 1 開始，在 tree 裡的行號 / From 1, counted in tree.
    int lines = 1;  ///< 從 line 開始有幾行 / How many lines, starting at line.
    /// 這幾行的內容，很長時只有前面的；檔案改過之後靠它找回位置
    /// The content of these lines, or of the first ones when there are many. It finds the place again after the file changed.
    QString code;
    /// 意見寫在被刪掉的行上；line 是它們後面那一行 / Written on deleted lines; line is the one after them.
    bool deletedLine = false;
    QString text;
    QString tree;
    QDateTime written;
    bool handled = false;
    QString note;  ///< 處理的說明 / How it was dealt with.
    /// Pull Request 上那串意見的網址；自己寫的是空的 / The link of the conversation on the pull request; empty for the user's own.
    QString source;
    /// 退回後才需要，舊回覆不能再結案 / Required only after reopening so a late reply cannot close a new round.
    QString replyRevision;

    bool operator==(const ReviewComment&) const = default;
};

QByteArray serializeReviewComments(const QList<ReviewComment>& comments, int lastId = 0);
QList<ReviewComment> readReviewComments(const QByteArray& json, int* lastId = nullptr);
/// 顯示用的位置，例如 a.py:12-18 / The place as shown, for example a.py:12-18.
QString commentPlace(const ReviewComment& comment);
/// 意見現在從第幾行開始（從 1 開始）；那幾行都改掉了就是空值
/// The comment's first line now, from 1; nothing when all of its lines were changed away.
std::optional<int> locateComment(const ReviewComment& comment, const QStringList& lines);
/// 提醒代理這些文字不是使用者寫的 / Reminds an agent that the user did not write this text.
QString othersWroteThis();
/// 給人貼給代理的文字 / The text for pasting to an agent.
QString reviewCommentsText(const QList<ReviewComment>& comments);

/// 一個專案的審查意見，存在檢查點旁邊，不寫進使用者的倉庫 / One project's review comments, kept beside its checkpoints and never
/// written to the user's repository.
class ReviewCommentStore final : public QObject {
    Q_OBJECT

public:
    explicit ReviewCommentStore(CheckpointQueue* queue, QObject* parent = nullptr);

    /// 換了專案 / The project changed.
    void reset();
    /// 第一次用到才從磁碟讀；讀好之後呼叫 ready / Read from disk on first use; ready runs once that is done.
    void whenLoaded(QObject* context, std::function<void()> ready);
    const QList<ReviewComment>& comments() const { return comments_; }
    const ReviewComment* find(int id) const;
    int openCount() const;
    const QString& storageError() const { return storageError_; }
    const QString& storagePath() const { return storagePath_; }
    const QByteArray& localCopy() const { return localCopy_; }
    bool busy() const { return loading_ || saving_; }
    bool saving() const { return saving_; }
    void retry();

    /// 回傳剛分配的編號，尚待載入或無法加入時回傳 0 / The allocated id, or zero when deferred until load or rejected.
    int add(ReviewComment comment);
    /// 放進 Pull Request 上的意見，已經有的略過 / Take in comments of a pull request, passing over those that are here already.
    void addFromPullRequest(const QList<ReviewComment>& comments);
    void remove(int id);
    void setHandled(int id, bool handled, const QString& note = {}, std::function<void(bool)> saved = {});
    /// 只清掉完成審查當時看過且未再更新的回覆 / Keep replies that arrived or changed while the review was being saved.
    void removeHandled(const QList<ReviewComment>& reviewed);

signals:
    void changed();
    void problem(const QString& text);
    void storageChanged();
    /// 別人（代理）處理了一則意見 / Someone else, an agent, dealt with a comment.
    void handled(const je::ReviewComment& comment);

private:
    int issueId();
    void save(std::function<void(bool)> done = {});
    void persist(std::function<void(bool)> done);

    CheckpointQueue* queue_;
    QList<ReviewComment> comments_;
    QList<std::function<void()>> waiting_;
    int lastId_ = 0;
    bool loaded_ = false;
    bool loading_ = false;
    bool saving_ = false;
    bool readable_ = false;
    std::shared_ptr<ReviewCommentFile> file_;
    QString storageError_;
    QString storagePath_;
    QByteArray localCopy_;
    quint64 writeNumber_ = 0;
    quint64 generation_ = 0;
};

}  // namespace je
