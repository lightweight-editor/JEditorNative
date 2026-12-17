#pragma once

#include "core/Comparison.h"

#include <QWidget>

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

private:
    void startComparison(const QString& initialLeft = {}, const QString& initialRight = {});
    void showChanges(bool first);
    void selectHunk(int index);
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
    int current_ = -1;
    bool running_ = false;
};

void showDiffWindow(QWidget* parent, const QString& title, const QString& diffText);

/// 並排差異與選用的統一格式分頁 / Side-by-side revisions with an optional unified diff tab.
void showSideBySideDiff(QWidget* parent, const QString& title, const QString& leftTitle, const QString& leftText,
                        const QString& rightTitle, const QString& rightText, const QString& unifiedText = {});

}  // namespace je
