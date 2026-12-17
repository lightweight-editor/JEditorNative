#pragma once

#include "core/ChartData.h"

#include <QWidget>

#include <memory>

namespace je {

/// 圖表只保留可繪製的採樣，原始資料由表格持有。
/// Only sampled points live here. The data table owns the original values.
class ChartView final : public QWidget {
    Q_OBJECT

public:
    enum class Kind { Line, Scatter, Bars, Ranked };
    explicit ChartView(QWidget* parent = nullptr);

    void setSeries(ChartSeries series);
    const ChartSeries& series() const { return series_; }
    void setKind(Kind kind);
    Kind kind() const { return kind_; }
    void savePng(const QString& path);

signals:
    void pointActivated(int row);
    void exported(const QString& error);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void select(int point);
    int nearest(const QPointF& position) const;

    ChartSeries series_;
    Kind kind_ = Kind::Line;
    QList<QPointF> anchors_;
    int selected_ = -1;
    bool exporting_ = false;
};

}  // namespace je
