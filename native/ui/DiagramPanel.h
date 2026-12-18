#pragma once

#include "syntax/PythonDiagram.h"

#include <QRectF>
#include <QWidget>

#include <memory>

class QComboBox;
class QLabel;
class QScrollArea;

namespace je {

struct DiagramSlot;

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
    QImage render() const;
    /// 某個類別方塊在畫布座標的位置（測試用）/ A class box in canvas coordinates, for tests.
    QRectF boxOf(int id) const;

signals:
    void classActivated(const QString& path, int line, int column);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    void layoutBoxes();
    double placeRow(const QList<DiagramSlot>& row, double x, double y);
    void paintScene(QPainter& painter) const;
    void paintBox(QPainter& painter, int id) const;
    void paintEdge(QPainter& painter, int edge) const;
    QList<QStringList> sectionsOf(int id) const;
    QSizeF boxSize(int id) const;
    double lineHeight() const;
    /// 以 16 像素行高設計的間距，依畫布字型放大 / A spacing designed for a 16-pixel line, enlarged with the canvas font.
    double metric(double designPixels) const;

    ClassDiagram diagram_;
    QList<QRectF> boxes_;
    /// 每條箭頭在中間層的中繼點，由上而下 / Each edge's waypoints in the layers it crosses, top to bottom.
    QList<QList<QPointF>> routes_;
    QSizeF scene_;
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
