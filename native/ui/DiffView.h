#pragma once

#include "core/Comparison.h"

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
             const QString& rightText, Mode mode);

    QString draftText() const;
    QPlainTextEdit* rightEditor() const { return right_; }

    // 審查視窗用：由它決定看哪一處、哪些已看過，工具列上的按鈕收起來
    // For the review window, which decides what is shown and what was seen; the buttons of the toolbar are hidden.
    void useExternalNavigation(int firstHunk);
    void selectHunk(int index);
    void setSeen(const QSet<int>& seen);
    int currentHunk() const { return current_; }
    /// 目前這一列在右邊檔案裡是第幾行（從 0 開始），沒有就是 -1 / The current row's line in the right file, from 0; -1 for none.
    int rightLineAtCursor() const;
    struct Line {
        int number = 0;  ///< 右邊檔案的行號，從 0 開始 / The line in the right file, from 0.
        QString text;
        bool deleted = false;  ///< 只有左邊有；number 是它後面那一行 / Only on the left; number is the line after it.
    };
    /// 目前這一列；檔案是空的就沒有 / The current row; nothing for an empty comparison.
    std::optional<Line> lineAtCursor() const;
    /// 標出有意見的行（右邊檔案的行號，從 0 開始）/ Mark the lines that have comments, by their number in the right file from 0.
    void setCommented(const QSet<int>& rightLines);
    /// 標出有審查提示的行 / Mark the lines that have a review hint.
    void setHinted(const QSet<int>& rightLines);
    /// 移到右邊檔案的這一行 / Move to this line of the right file.
    void showRightLine(int line);
    /// 比較完成、游標移動之後 / After the comparison is ready and after the cursor moves.
    std::function<void()> onCurrentChanged;

private:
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
    /// 對齊後每一列在右邊檔案的行號 / The right file's line of each aligned row.
    QList<int> rightLines_;
    QSet<int> seen_;
    QSet<int> commented_;
    QSet<int> hinted_;
    int firstHunk_ = 0;
    int current_ = -1;
    bool running_ = false;
};

void showDiffWindow(QWidget* parent, const QString& title, const QString& diffText);

/// 並排差異與選用的統一格式分頁 / Side-by-side revisions with an optional unified diff tab.
void showSideBySideDiff(QWidget* parent, const QString& title, const QString& leftTitle, const QString& leftText,
                        const QString& rightTitle, const QString& rightText, const QString& unifiedText = {});

}  // namespace je
