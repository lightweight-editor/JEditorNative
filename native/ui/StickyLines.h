#pragma once

#include <QList>
#include <QWidget>

class QTimer;

namespace je {

class CodeEditor;

/// 固定行（PyCharm 的 Sticky Lines）：捲動時外層類別與函式的標頭留在編輯器頂端，點一下跳過去。
/// 只在捲動或編輯後短暫延遲時重算；沒有要固定的行時整個隱藏。
/// Sticky lines (PyCharm's): while scrolling, the headers of the enclosing classes and functions stay at
/// the top of the editor; a click jumps there. Recomputed shortly after scrolling or editing; hidden
/// when nothing needs pinning.
class StickyLines : public QWidget {
    Q_OBJECT

public:
    StickyLines(CodeEditor* editor, int limit);

    void setLimit(int limit);
    const QList<int>& lines() const { return lines_; }
    void refreshNow();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    QList<int> headersFor(int line) const;

    CodeEditor* editor_;
    QTimer* timer_;
    int limit_;
    QList<int> lines_;
};

}  // namespace je
