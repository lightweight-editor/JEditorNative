#pragma once

#include <QWidget>

class QPainter;
class QTimer;

namespace je {

class CodeEditor;

/// JEditor 的 Minimap：整份檔案依每行的縮排與長度畫成細條，標出目前畫面、診斷、Git 變更與搜尋結果；點擊或拖曳就捲到那裡。
/// 不快取圖片，每次重畫只讀看得到的那幾百列，所以除了這個元件本身不佔記憶體；預設關閉，關掉時元件會刪除。
/// JEditor's minimap: the whole file as thin bars following each line's indentation and length, marking the
/// visible part, diagnostics, Git changes and search hits; a click or drag scrolls there. Nothing is cached:
/// each paint reads only the few hundred rows it draws, so it costs no memory beyond the widget itself. It is
/// off by default and deleted when turned off.
class Minimap final : public QWidget {
public:
    explicit Minimap(CodeEditor* editor);
    QSize sizeHint() const override;
    /// 第 y 個像素列對應的行，給點擊與測試用 / The line under pixel row y, for clicks and tests.
    int lineAtY(int y) const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    double pixelsPerLine() const;
    void scrollToY(int y);
    void paintLines(QPainter& painter, const QRect& exposed, double perLine) const;
    void paintVisibleBand(QPainter& painter, double perLine) const;
    void paintMarks(QPainter& painter, double perLine) const;

    CodeEditor* editor_;
    QTimer* refresh_;
};

}  // namespace je
