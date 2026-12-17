#pragma once

#include <QPointer>
#include <QTextCursor>
#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QToolButton;

namespace je {

class CodeEditor;

/// 編輯器下方的尋找與取代列（Ctrl+F、Ctrl+R）/ The find and replace bar under the editor (Ctrl+F, Ctrl+R).
class FindBar : public QWidget {
    Q_OBJECT

public:
    static constexpr int kMaxHighlights = 10000;

    explicit FindBar(QWidget* parent = nullptr);

    void setEditor(CodeEditor* editor);
    void showBar(bool withReplace);
    void findNext(bool backward);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void createLayout();
    /// 只在選取範圍內找（PyCharm 的 Search in Selection Only，Ctrl+Alt+E）/ Search inside the selection only.
    void setInSelection(bool on);
    bool inScope(qsizetype start, qsizetype end) const;
    void remember(QLineEdit* field);
    void showHistory(QLineEdit* field);
    void refreshMatches();
    void replaceOne();
    void replaceAll();
    void closeBar();

    QPointer<CodeEditor> editor_;
    QLineEdit* find_;
    QLineEdit* replace_;
    QCheckBox* caseSensitive_;
    QCheckBox* wholeWord_;
    QCheckBox* regex_;
    QCheckBox* inSelection_;
    // 選取範圍用 QTextCursor 記住，編輯之後位置會自己跟著移動 / Kept as a cursor, so edits move it along.
    QTextCursor scope_;
    int scopeStart_ = -1;
    int scopeEnd_ = -1;
    void syncScope();
    QLabel* count_;
    QToolButton* replaceButton_;
    QToolButton* replaceAllButton_;
};

}  // namespace je
