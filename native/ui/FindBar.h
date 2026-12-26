#pragma once

#include <QList>
#include <QPointer>
#include <QRegularExpression>
#include <QTextCursor>
#include <QWidget>

#include <atomic>
#include <memory>
#include <optional>
#include <utility>

class QLabel;
class QLineEdit;
class QTimer;
class QToolButton;

namespace je {

class CodeEditor;
class TabPageRow;

/// 分頁列下方、編輯器上方的尋找與取代列（Ctrl+F、Ctrl+R）；跟著使用中的編輯器換到它那一組分頁
/// The find and replace bar between the tab row and the editor (Ctrl+F, Ctrl+R). It follows the active editor into
/// its tab group.
class FindBar : public QWidget {
    Q_OBJECT

public:
    /// 最多標示幾個符合處；每個標示都是一個額外選取，太多會拖慢每次重繪與游標移動，總數照算。
    /// At most this many matches are highlighted. Each is an extra selection that slows every repaint and
    /// caret move; the total is still counted.
    static constexpr int kMaxHighlights = 2000;
    /// 不超過這麼多字元的文件在 UI 執行緒上立刻找；更大的停止打字後在工作執行緒找。
    /// Documents up to this many characters are searched at once on the UI thread; larger ones on a worker
    /// once typing pauses.
    static constexpr int kSyncSearchChars = 200000;
    static constexpr int kSearchDelayMs = 150;

    /// 一次搜尋的結果：前 kMaxHighlights 個符合處的 [開始, 結束)，以及範圍內的總數。
    /// One search's result: [start, end) of the first kMaxHighlights matches and the total in scope.
    struct Matches {
        QList<std::pair<int, int>> spans;
        int total = 0;
        QList<int> resumeOffsets;
    };
    /// 純函式，可在任何執行緒執行；scopeStart 小於 0 表示整份文件；cancel 設起來就提早結束。
    /// A pure function for any thread. A negative scopeStart means the whole document; it returns early
    /// once cancel is set.
    static Matches collectMatches(const QString& text, const QRegularExpression& pattern, int scopeStart, int scopeEnd,
                                  const std::atomic_bool* cancel = nullptr);

    explicit FindBar(QWidget* parent = nullptr);
    ~FindBar() override;

    void setEditor(CodeEditor* editor);
    void showBar(bool withReplace);
    void findNext(bool backward);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    void createLayout();
    void connectControls();
    void setReplaceVisible(bool visible);
    std::optional<QRegularExpression> pattern() const;
    /// 目前選取的是第幾個符合處，不在符合處上是 0 / Which match the caret has selected, 1-based; 0 when it is on none.
    int currentMatch() const;
    int searchOffset(int position) const;
    void updateCount();
    /// 只在選取範圍內找（PyCharm 的 Search in Selection Only，Ctrl+Alt+E）/ Search inside the selection only.
    void setInSelection(bool on);
    void remember(QLineEdit* field);
    void showHistory(QLineEdit* field);
    void refreshMatches();
    void searchInBackground();
    void showMatches(const Matches& matches);
    void cancelSearch();
    void replace(bool all);
    void replaceRange(int from, int to, const QString& text);
    void closeBar();

    QPointer<CodeEditor> editor_;
    QLineEdit* find_;
    QLineEdit* replace_;
    QToolButton* caseSensitive_;
    QToolButton* wholeWord_;
    QToolButton* regex_;
    QToolButton* inSelection_;
    QToolButton* expand_;
    Matches matches_;
    TabPageRow* place_;
    // 選取範圍用 QTextCursor 記住，編輯之後位置會自己跟著移動 / Kept as a cursor, so edits move it along.
    QTextCursor scope_;
    int scopeStart_ = -1;
    int scopeEnd_ = -1;
    void syncScope();
    QLabel* count_;
    QToolButton* replaceButton_;
    QToolButton* replaceAllButton_;
    QTimer* searchTimer_;
    // 進行中的背景搜尋；文字或條件一改就設起來並換新的，舊結果到了也丟掉
    // The running background search. Any change to the text or the pattern sets it and starts a new one, so
    // a stale result is dropped when it arrives.
    std::shared_ptr<std::atomic_bool> search_;
};

}  // namespace je
