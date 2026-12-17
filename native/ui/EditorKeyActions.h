#pragma once

#include <QEvent>
#include <QObject>
#include <QPoint>

class QKeyEvent;
class QMouseEvent;

namespace je {

class CodeEditor;

/// 只在編輯器裡有意義、不能當成整個視窗快捷鍵的按鍵（別的元件也用同一組鍵）：Split Line（Ctrl+Enter）、
/// Insert 覆寫模式、Tab 跳出右括號、Ctrl+Up/Down 捲動、Ctrl+M 置中、Ctrl+Shift+T 前往測試、Esc 清掉固定標示，
/// 以及 Alt+拖曳（或欄選取模式）的欄選取。
/// Keys that only make sense in the editor and cannot be window-wide shortcuts because other widgets
/// use them too: Split Line (Ctrl+Enter), Insert/Overwrite, Tab out of a closing bracket, Ctrl+Up/Down
/// scrolling, Ctrl+M to centre, Ctrl+Shift+T Go to Test, Esc clearing sticky highlights, and column
/// selection by Alt+drag (or in column selection mode).
class EditorKeyActions : public QObject {
    Q_OBJECT

public:
    explicit EditorKeyActions(CodeEditor* editor);

    /// 欄選取模式（Alt+Shift+Insert）：開著時一般拖曳就是欄選取 / Column mode: a plain drag selects a column.
    static void setColumnMode(bool on);
    static bool columnMode();

signals:
    void goToTestRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    bool handleKey(QKeyEvent* event);
    bool handleMouse(QEvent::Type type, QMouseEvent* event);
    void splitLine();
    void scrollKeepingCaret(int lines);
    bool jumpOutOfClosing();
    void selectColumn(const QPoint& from, const QPoint& to);

    CodeEditor* editor_;
    bool dragging_ = false;
    QPoint dragStart_;
};

}  // namespace je
