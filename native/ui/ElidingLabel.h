#pragma once

#include <QLabel>
#include <QPainter>

namespace je {

/// 空間不夠時以省略號截斷文字的標籤，狀態列在窄視窗或高縮放下才不會被撐開。
/// A label that elides its text when space runs short, so the status bar does not force the window
/// wider in a narrow window or at high scaling.
class ElidingLabel : public QLabel {
public:
    using QLabel::QLabel;

    QSize minimumSizeHint() const override {
        // 最少只要放得下省略號 / At least room for the ellipsis.
        return {fontMetrics().horizontalAdvance(QStringLiteral("…")), QLabel::minimumSizeHint().height()};
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        const QRect area = contentsRect();
        painter.setPen(palette().color(foregroundRole()));
        painter.drawText(area, Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(text(), Qt::ElideRight, area.width()));
    }
};

}  // namespace je
