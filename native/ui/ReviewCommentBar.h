#pragma once

#include "core/ReviewComments.h"

#include <QHash>
#include <QSet>
#include <QWidget>

class QCheckBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

namespace je {

/// 審查視窗下方的意見：寫一則、看代理處理了哪些、一次交出去。沒有意見也沒有在寫時不佔空間。
/// The comments below the review window: write one, see which ones an agent has dealt with, and hand them over together. It takes
/// no room while there are none and none is being written.
class ReviewCommentBar final : public QWidget {
    Q_OBJECT

public:
    ReviewCommentBar(ReviewCommentStore* store, QWidget* parent);

    /// 開始寫；draft 帶著位置，文字由使用者填 / Start writing. draft holds the place and the user fills in the text.
    void setProject(const QString& folder);
    void compose(const ReviewComment& draft);
    bool isComposing() const;
    bool listHasFocus() const;
    /// 清單上選取的意見；沒有就是 0 / The comment selected in the list; 0 for none.
    int currentId() const;
    void setHandoff(int number, const QList<int>& ids);
    void setReconsider(const QHash<int, int>& lines);
    bool includes(int id) const;

signals:
    void filterChanged();
    /// 要看這則意見的位置，或它之後的修改 / Show where this comment is, or what changed since.
    void activated(int id);
    /// 還沒處理的意見要送進終端機 / The open comments are to go to the terminal.
    void sendRequested(const QString& text);
    void draftRequested(const QList<int>& ids);
    void workflowRequested(const QList<int>& ids);
    void message(const QString& text);
    void composingEnded();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

public:
    void copyOpen();
    void sendOpen();

private:
    QWidget* createStorageNotice();
    void createList();
    QList<int> checkedIds() const;
    void refill();
    void save();
    void endComposing();
    QList<ReviewComment> openComments() const;

    ReviewCommentStore* store_;
    QWidget* composer_;
    QLabel* place_;
    QPlainTextEdit* edit_;
    QCheckBox* filter_;
    int handoff_ = 0;
    QSet<int> handoffIds_;
    QHash<int, int> reconsider_;
    QWidget* listArea_;
    QListWidget* list_;
    bool checkedOnPress_ = false;
    QPushButton* reopen_;
    struct SavedDraft {
        ReviewComment comment;
        int anchor = 0;
        int position = 0;
    };
    QString project_;
    QHash<QString, SavedDraft> drafts_;
    ReviewComment draft_;
};

}  // namespace je
