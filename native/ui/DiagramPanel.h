#pragma once

#include "syntax/PythonDiagram.h"

#include <QFont>
#include <QImage>
#include <QPalette>
#include <QRectF>
#include <QWidget>

#include <memory>

class QComboBox;
class QLabel;
class QScrollArea;

namespace je {

struct DiagramSlot;

/// 排好版的類別圖與畫它需要的調色盤和字型。整份是普通的值，可以複製到工作執行緒畫成 QImage
/// （QImage 與 QPainter 不限 UI 執行緒，QPixmap 與元件才有限制）。
/// A laid-out class diagram plus the palette and font that paint it. It is a plain value, so a copy can
/// be painted into a QImage on a worker thread (QImage and QPainter are not tied to the UI thread;
/// QPixmap and widgets are).
struct DiagramDrawing {
    ClassDiagram diagram;
    QList<QRectF> boxes;
    /// 每條箭頭在中間層的中繼點，由上而下 / Each edge's waypoints in the layers it crosses, top to bottom.
    QList<QList<QPointF>> routes;
    QSizeF scene;
    QPalette palette;
    QFont font;

    /// 依 font 排出方塊與箭頭路線 / Lay out the boxes and edge routes with font.
    void layout();
    void paint(QPainter& painter) const;
    /// 匯出用的像素大小；空的或太大時回傳空的 QSize / The export size in pixels; empty when blank or too large.
    QSize exportSize() const;
    /// 畫成匯出用的圖片（任何執行緒皆可）；沒有可匯出的內容時回傳空圖。
    /// Paint the export image, on any thread; a null image when there is nothing to export.
    QImage toImage() const;

private:
    double placeRow(const QList<DiagramSlot>& row, double x, double y);
    void paintBox(QPainter& painter, int id) const;
    void paintEdge(QPainter& painter, int edge) const;
    QList<QStringList> sectionsOf(int id) const;
    QSizeF boxSize(int id) const;
    double lineHeight() const;
    /// 以 16 像素行高設計的間距，依字型放大 / A spacing designed for a 16-pixel line, enlarged with the font.
    double metric(double designPixels) const;
};

/// 畫出類別圖：分層排好的方塊與 UML 繼承箭頭。只在資料或縮放改變時重新排版。
/// Paints a class diagram: layered boxes with UML generalization arrows. Layout reruns only when the
/// data or zoom changes.
class DiagramCanvas final : public QWidget {
    Q_OBJECT

public:
    explicit DiagramCanvas(QWidget* parent = nullptr);
    void setDiagram(ClassDiagram diagram);
    void setZoom(double zoom);
    double zoom() const { return zoom_; }
    /// 目前的圖連同畫布的調色盤與字型，供工作執行緒匯出 / The current drawing with the canvas palette and font, for a worker.
    DiagramDrawing drawing() const;
    QImage render() const { return drawing().toImage(); }
    /// 某個類別方塊在畫布座標的位置（測試用）/ A class box in canvas coordinates, for tests.
    QRectF boxOf(int id) const;

signals:
    void classActivated(const QString& path, int line, int column);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    DiagramDrawing drawing_;
    double zoom_ = 1.0;
};

/// Diagrams 工具視窗：目前 Python 檔或其資料夾的類別圖；掃描在工作執行緒。
/// The Diagrams tool window: a class diagram of the current Python file or its folder, scanned on a worker.
class DiagramPanel final : public QWidget {
    Q_OBJECT

public:
    explicit DiagramPanel(QWidget* parent = nullptr);
    ~DiagramPanel() override;
    void showFor(const QString& file, const QHash<QString, QString>& buffers);
    DiagramCanvas* canvas() const { return canvas_; }

signals:
    void classActivated(const QString& path, int line, int column);
    void message(const QString& text);

private:
    void refresh();
    void saveImage();
    void cancel();

    QComboBox* kind_;
    QComboBox* scope_;
    QLabel* summary_;
    QScrollArea* scroll_;
    DiagramCanvas* canvas_;
    QString file_;
    QHash<QString, QString> buffers_;
    std::shared_ptr<std::atomic_bool> cancel_;
};

}  // namespace je
