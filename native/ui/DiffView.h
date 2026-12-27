#pragma once

#include "core/Comparison.h"
#include "core/SpaceChanges.h"

#include <QList>
#include <QSet>
#include <QWidget>

#include <functional>
#include <optional>

class QColor;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTimer;

namespace je {

// 歷史版本維持唯讀。比較工作檔時，右欄是可復原的草稿，直到使用者按下套用。
// Revisions stay immutable. A working comparison stages undoable changes in the right pane until applied.
class DiffView final : public QWidget {
public:
    enum class Mode { Revisions, Draft };

    DiffView(QWidget* parent, const QString& leftTitle, const QString& leftText, const QString& rightTitle,
             const QString& rightText, Mode mode, std::optional<SpaceMeaning> ignoreSpace = {});

    QString draftText() const;
    QPlainTextEdit* rightEditor() const { return right_; }

    // 審查視窗用：由它決定看哪一處、哪些已看過，工具列上的按鈕收起來
    // For the review window, which decides what is shown and what was seen; the buttons of the toolbar are hidden.
    void useExternalNavigation(int firstHunk);
    void setFoldUnchanged(bool enabled);
    void selectHunk(int index);
    void setSeen(const QSet<int>& seen);
    int currentHunk() const { return current_; }
    /// 目前這一列在右邊檔案裡是第幾行（從 0 開始），沒有就是 -1 / The current row's line in the right file, from 0; -1 for none.
    int rightLineAtCursor() const;
    struct Lines {
        int number = 0;  ///< 第一行在右邊檔案的行號，從 0 開始 / The first line's number in the right file, from 0.
        int count = 1;
        QString text;
        bool deleted = false;  ///< 只有左邊有；number 是它們後面那一行 / Only on the left; number is the line after them.
    };
    /// 選取的行，沒有選取就是目前這一行；檔案是空的就沒有
    /// The selected lines, or the current one without a selection; nothing for an empty comparison.
    std::optional<Lines> selectedLines() const;
    /// 標出有意見的行（右邊檔案的行號，從 0 開始）/ Mark the lines that have comments, by their number in the right file from 0.
    void setCommented(const QSet<int>& rightLines);
    /// 標出有審查提示的行 / Mark the lines that have a review hint.
    void setHinted(const QSet<int>& rightLines);
    /// 移到右邊檔案的這一行 / Move to this line of the right file.
    void showRightLine(int line);
    /// 比較完成、游標移動之後 / After the comparison is ready and after the cursor moves.
    std::function<void()> onCurrentChanged;

private:
    struct Fold {
        int first;
        int last;
    };
    void foldContext();
    void reveal(int first, int last);
    void revealSelection(const QPlainTextEdit* view);
    void revealMarks(const QSet<int>& lines);
    void applyFolds();
    void placeButtons(QPlainTextEdit* view);
    void startComparison(const QString& initialLeft = {}, const QString& initialRight = {});
    void showChanges(bool first);
    void paintHunks();
    void paintLines(const QSet<int>& rightLines, QColor color);
    void trackCursor(const QPlainTextEdit* view);
    void acceptLeft();
    void updateActions();
    void configureToolbar();

    QPlainTextEdit* left_;
    QPlainTextEdit* right_;
    QPushButton* accept_;
    QPushButton* next_;
    QPushButton* previous_;
    QLabel* status_;
    QTimer* timer_;
    Mode mode_;
    TextComparison comparison_;
    /// 給了就把只差空白的行對在一起，並畫得比較淡 / When set, lines that differ only in space face each other and are painted fainter.
    std::optional<SpaceMeaning> ignoreSpace_;
    /// 對齊後每一列的種類，和它在右邊檔案的行號 / The kind of each aligned row, and its line in the right file.
    QList<SideBySideRow::Kind> kinds_;
    QList<int> rightLines_;
    QSet<int> seen_;
    QSet<int> commented_;
    QSet<int> hinted_;
    QList<Fold> folds_;
    bool foldUnchanged_ = false;
    bool layingOut_ = false;
    int firstHunk_ = 0;
    int current_ = -1;
    bool running_ = false;
};

void showDiffWindow(QWidget* parent, const QString& title, const QString& diffText);

/// 並排差異與選用的統一格式分頁 / Side-by-side revisions with an optional unified diff tab.
void showSideBySideDiff(QWidget* parent, const QString& title, const QString& leftTitle, const QString& leftText,
                        const QString& rightTitle, const QString& rightText, const QString& unifiedText = {});

}  // namespace je
