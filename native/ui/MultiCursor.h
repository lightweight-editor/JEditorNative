#pragma once

#include <QList>
#include <QObject>
#include <QTextCursor>

#include <functional>

class QKeyEvent;
class QPainter;
class QPlainTextEdit;

namespace je {

/// 多重游標（PyCharm 的 Alt+J、Alt+Shift+點擊）：主游標仍是編輯器自己的，其餘的放在這裡。
/// 打字、刪除、換行與移動套用到所有游標，並合成一個復原步驟。
/// Multiple carets, as with PyCharm's Alt+J and Alt+Shift+click: the main caret stays the editor's
/// own and the others live here. Typing, deleting, Enter and movement apply to every caret as one
/// undo step.
class MultiCursor : public QObject {
    Q_OBJECT

public:
    explicit MultiCursor(QPlainTextEdit* editor);

    bool isActive() const { return !extra_.isEmpty(); }
    const QList<QTextCursor>& extraCursors() const { return extra_; }

    /// 沒有選取時先選起游標下的字；否則加入下一個相同文字 / Select the word first, then add the next occurrence.
    void addNextOccurrence();
    void removeLastOccurrence();
    void selectAllOccurrences();
    /// 在某處加上游標，已有的就移除 / Add a caret at a position, or remove the one already there.
    void toggleCaretAt(int position);
    void clear();
    /// 直接換成這些額外游標（欄選取、每行行尾加游標）/ Replace the extra carets (column selection, carets at line ends).
    void setExtraCursors(const QList<QTextCursor>& cursors);

    /// 多重游標作用時處理按鍵；回傳是否已處理 / Handle a key while carets are active; whether it was handled.
    bool handleKey(QKeyEvent* event);

    /// 在編輯區畫出額外的游標與選取 / Paint the extra carets and selections in the viewport.
    void paint(QPainter& painter) const;

private:
    QList<QTextCursor> allCursors() const;
    void applyToAll(const std::function<void(QTextCursor&)>& operation);
    bool moveAll(QKeyEvent* event);
    bool clipboardKey(QKeyEvent* event);
    void removeDuplicates();
    void reveal(const QTextCursor& cursor);
    void paintSelection(QPainter& painter, const QTextCursor& cursor) const;
    bool selectWordIfNeeded();

    QPlainTextEdit* editor_;
    QList<QTextCursor> extra_;
};

}  // namespace je
