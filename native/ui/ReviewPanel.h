#pragma once

#include "core/Review.h"

#include <QSet>
#include <QWidget>

#include <functional>
#include <optional>

class QComboBox;
class QLabel;
class QListView;
class QModelIndex;
class QPushButton;
class QTimer;
class QToolButton;
class QVBoxLayout;

namespace je {

class CheckpointQueue;
class DiffView;
enum class IconId;
class ReviewCommentBar;
class ReviewCommentStore;
struct ReviewComment;
class ReviewFileModel;
class ReviewHintList;

/// 審查視窗：左邊是改過的檔案，右邊是並排差異，全部能只用鍵盤操作。
/// 清單隨著檔案變動更新，但正在看的那個檔案不會自己跳掉。
/// The review window: changed files on the left, a side-by-side diff on the right, all usable from the keyboard alone.
/// The list follows changes on disk, but the file being read never moves by itself.
class ReviewPanel final : public QWidget {
    Q_OBJECT

public:
    using ProblemsReady = std::function<void(const QList<Diagnostic>& problems, bool complete)>;
    struct Hooks {
        /// 相對於倉庫根目錄的路徑，行號從 0 開始 / The path is relative to the repository root and lines count from 0.
        std::function<void(const QString& path, int line)> openFile;
        std::function<bool(const QString& path)> hasUnsavedChanges;
        /// 把文字放進代理的終端機，不替使用者送出；放不進去時改成複製。結果由它自己說明
        /// Puts text in an agent's terminal without submitting it, or copies it when that does not work. It reports the result itself.
        std::function<void(const QString& text)> sendToAgent;
        /// 檔案現在的問題；text 是畫面上的內容，磁碟或編輯器裡的不一樣時算沒有檢查。可以是空的
        /// The file's problems now. text is the content on screen; when the disk or the editor has something else, it counts as not
        /// checked. May be empty.
        std::function<void(const QString& path, const QString& text, const ProblemsReady& ready)> problems;
        /// 量過之後檔案又改了，標記就對不上，改設 outdated。可以是空的 / When the file changed after the measurement the marks no
        /// longer fit, and outdated is set instead. May be empty.
        std::function<QList<CoverageMark>(const QString& path, bool* outdated)> coverage;
    };

    ReviewPanel(CheckpointQueue* queue, ReviewCommentStore* comments, Hooks hooks, QWidget* parent);

    /// 換了專案 / The project changed.
    void reset();
    void refresh();
    void reviewHandoff(int number, const Checkpoint& point, const QList<int>& commentIds, const QString& confirmedTree = {},
                       const QDateTime& confirmedAt = {}, const QStringList& scope = {});
    /// 磁碟上的檔案有變動 / Files on disk changed.
    void filesChanged();
    /// 換了一份覆蓋率報表 / Another coverage report is selected.
    void coverageChanged();
    const Review& review() const { return review_; }
    bool isLoading() const { return loading_; }
    bool hasShownDifference() const { return hasShownDifference_; }
    int unseenCount() const;
    /// 目前看的檔案與第幾處；沒有就是 -1 / The file and the change being read; -1 for none.
    int currentFile() const { return file_; }
    int currentHunk() const { return hunk_; }

    // 每個動作都有一個單鍵的快捷鍵 / Each action has a single-key shortcut.
    void step(int direction);
    void stepFile(int direction);
    void markSeen(bool wholeFile);
    void revertCurrent();
    void undoLastRevert();
    void openCurrent();
    void finish();
    void comment();
    void showComment(int id);
    void stepHint(int direction);

signals:
    void handoffConfirmed(int number, const QString& tree, const QDateTime& when);
    void handoffInspected(int number, const QString& tree, int unseen, int outside, int reconsider);
    void draftRequested(const QList<int>& ids);
    void workflowRequested(const QList<int>& ids);
    void message(const QString& text);
    /// 沒看過的修改數變了 / The number of unseen changes moved.
    void unseenChanged(int count);
    /// 第一個差異畫好了 / The first difference is on screen.
    void differenceShown();

protected:
    bool event(QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    enum class HintTarget { None, First, Last };
    struct Place {
        int file = -1;
        int hunk = -1;
    };
    struct CommentFilter {
        int number = 0;
        QList<int> ids;
        QString tree;
        QDateTime time;
    };

    void createHandoffControls(QVBoxLayout* layout);
    QString comparisonLabel() const;
    void updateHandoff(int unseen);
    void createToolbar(QVBoxLayout* layout);
    QToolButton* addButton(IconId picture, const QString& text, const QList<QKeySequence>& keys, std::function<void()> action);
    void addKeys(const QList<QKeySequence>& keys, const std::function<void()>& action);
    void chooseBase(int index);
    void switchBase(const ReviewRequest& request, CommentFilter filter, int wantedComment = 0);
    void fillBases();
    void findFork();
    void load();
    void accept(Review review);
    void apply(Review review, bool keepView);
    void goTo(Place place, HintTarget target = HintTarget::None);
    void readFile(const ReviewFile& file, HintTarget target);
    void showTexts(const ReviewFile& file, const ReviewTexts& texts, HintTarget target = HintTarget::None);
    void setView(QWidget* view);
    std::optional<Place> nextUnseen(Place from) const;
    int fileIndex(const QString& path) const;
    bool isSeen(Place place) const;
    /// 哪些修改自動算看過；選擇會記住 / Which changes count as seen by themselves; the choice is remembered.
    void changeRule(SeenRule rule);
    void updateStatus();
    void updateSeenMarks();
    void updateCommentMarks();
    void askForProblems();
    void updateHints();
    void showHint(const ReviewHint& hint);
    /// 意見在畫面上這份內容的第幾行，從 0 開始 / The comment's line in the content on screen, from 0.
    int lineOf(const ReviewComment& comment) const;
    void createComments(QVBoxLayout* layout);
    void sendComments(const QString& text);
    void recordFinished();
    void showSkipped();
    QString describeWhole(const ReviewFile& file) const;
    QToolButton* createRuleButton(IconId picture, const QString& name, const QString& text, bool SeenRule::*choice);
    void readImages(const ReviewFile& file);

    CheckpointQueue* queue_;
    Hooks hooks_;
    ReviewFileModel* model_;
    QListView* list_;
    QComboBox* bases_;
    QToolButton* fold_ = nullptr;
    QLabel* status_;
    QLabel* notice_;
    QWidget* area_;
    QWidget* view_ = nullptr;
    DiffView* diff_ = nullptr;
    QTimer* reloadTimer_;
    ReviewCommentStore* comments_;
    ReviewCommentBar* commentBar_;
    ReviewHintList* hintList_;

    ReviewRequest request_;
    CommentFilter active_;
    QWidget* handoffControls_ = nullptr;
    QLabel* handoffStatus_ = nullptr;
    QPushButton* remember_ = nullptr;
    QPushButton* toggle_ = nullptr;
    std::optional<CommentFilter> pendingFilter_;
    quint64 selection_ = 0;
    Review review_;
    /// 正在看的檔案已經又變了，等使用者按重新整理 / A newer review, kept back because the file being read changed.
    std::optional<Review> newer_;
    std::optional<ForkPoint> fork_;
    QList<QList<RevertedFile>> reverted_;
    int file_ = -1;
    int hunk_ = -1;
    quint64 generation_ = 0;
    quint64 shown_ = 0;
    bool loading_ = false;
    bool loadAgain_ = false;
    bool forced_ = true;
    bool reverting_ = false;
    QSet<QString> finishing_;
    bool hasShownDifference_ = false;
    SeenRule rule_;
    /// 讀好審查或畫好差異之後，要移到的意見 / The comment to move to once the review is read or its difference is drawn.
    int wantedComment_ = 0;
    QStringList shownLines_;
    ReviewTexts shownTexts_;
    /// 目前這個檔案在新寫的行裡的問題 / The current file's problems on the lines that were written.
    QList<ReviewHint> problems_;
    bool problemsMissing_ = false;
};

}  // namespace je
