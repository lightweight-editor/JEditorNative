#pragma once

#include "core/Checkpoints.h"

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace je {

/// 審查時寫在某一行的意見。代理處理後會附上說明，並留下寫意見當時的樹，好看出之後改了什麼。
/// A comment written on a line during a review. Once an agent has dealt with it, it carries a note, and the tree of the moment it
/// was written shows what has changed since.
struct ReviewComment {
    int id = 0;
    /// 相對於倉庫根目錄 / Relative to the repository root.
    QString path;
    int line = 0;  ///< 從 1 開始，在 tree 裡的行號 / From 1, counted in tree.
    /// 那一行的內容；檔案改過之後靠它找回位置 / The line's content, which finds the place again after the file changed.
    QString code;
    /// 意見寫在被刪掉的一行上；line 是它後面那一行 / Written on a deleted line; line is the one after it.
    bool deletedLine = false;
    QString text;
    QString tree;
    QDateTime written;
    bool handled = false;
    QString note;  ///< 處理的說明 / How it was dealt with.

    bool operator==(const ReviewComment&) const = default;
};

QByteArray serializeReviewComments(const QList<ReviewComment>& comments);
QList<ReviewComment> readReviewComments(const QByteArray& json);
/// 意見現在在第幾行（從 1 開始）；那一行已經改掉就是空值 / The comment's line now, from 1; nothing when that line was changed away.
std::optional<int> locateComment(const ReviewComment& comment, const QStringList& lines);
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

    void add(ReviewComment comment);
    void remove(int id);
    void setHandled(int id, bool handled, const QString& note = {});
    /// 看完之後不再需要處理過的意見 / Handled comments are no longer needed once the review is finished.
    void removeHandled();

signals:
    void changed();
    /// 別人（代理）處理了一則意見 / Someone else, an agent, dealt with a comment.
    void handled(const je::ReviewComment& comment);

private:
    void save();

    CheckpointQueue* queue_;
    QList<ReviewComment> comments_;
    QList<std::function<void()>> waiting_;
    int nextId_ = 1;
    bool loaded_ = false;
    bool loading_ = false;
    quint64 generation_ = 0;
};

}  // namespace je
