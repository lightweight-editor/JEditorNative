#include "ui/ChartView.h"

#include "core/BackgroundTasks.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QFutureWatcher>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <utility>

namespace je {

namespace {

using Kind = ChartView::Kind;
// 留白、刻度寬與點選半徑以 16 像素行高設計，依繪圖字型換算，大字型時圖表跟著放大。
// Padding, tick width and hit radius are designed for a 16-pixel line and follow the drawing font, so
// the chart grows with larger fonts.
constexpr double kDesignLineHeight = 16.0;
constexpr int kPadding = 8;
constexpr int kMinPlotWidth = 120;
constexpr int kMinPlotHeight = 90;
// 繪製時至少要有幾行寬，否則只畫背景 / The plot needs at least this many lines of width, or only the background is drawn.
constexpr int kMinPlotLines = 4;
constexpr int kHitRadius = 16;
constexpr int kExportWidth = 1200;
constexpr int kExportHeight = 640;
constexpr int kExportFont = 18;
constexpr int kMarkerLimit = 80;

struct Scale {
    double low;
    double high;

    double fraction(double value) const {
        if (low == high) {
            return 0.5;
        }
        // 兩端皆為有限值，相減仍可能超出 double 範圍。
        // Even finite endpoints can have an unrepresentable difference.
        if (!std::isfinite(high - low)) {
            return (value / 2 - low / 2) / (high / 2 - low / 2);
        }
        return (value - low) / (high - low);
    }

    void include(double value) {
        low = std::min(low, value);
        high = std::max(high, value);
    }
};

struct Colours {
    QColor background;
    QColor text;
    QColor accent;
    QColor grid;
};

Colours colours(const QPalette& palette) {
    auto grid = palette.text().color();
    constexpr int kFaint = 42;
    grid.setAlpha(kFaint);
    return {palette.base().color(), palette.text().color(), currentTheme().accent, grid};
}

// 只放大不縮小：小字型時維持原本的版面 / Only enlarge, so small fonts keep the original layout.
double fontScale(int lineHeight) {
    return std::max(1.0, lineHeight / kDesignLineHeight);
}

QString valueText(double value) {
    constexpr int kDigits = 6;
    return QString::number(value, 'g', kDigits);
}

QString pointText(const ChartSeries& series, const ChartPoint& point) {
    return QStringLiteral("%1   %2       %3   %4")
        .arg(series.xName, point.label.isEmpty() ? valueText(point.x) : point.label, series.yName, valueText(point.y));
}

class Drawing {
public:
    Drawing(QPainter& painter, const ChartSeries& series, Kind kind, Colours palette, int selected)
        : p_(painter), series_(series), kind_(kind), colours_(std::move(palette)), selected_(selected),
          bounds_(p_.viewport()), scale_(fontScale(p_.fontMetrics().height())), padding_(kPadding * scale_),
          line_(p_.fontMetrics().height() + padding_), count_(static_cast<int>(series.points.size())) {}

    QList<QPointF> render() {
        p_.fillRect(bounds_, colours_.background);
        if (!count_ || bounds_.width() < kMinPlotLines * line_ || bounds_.height() < 2 * line_) {
            return {};
        }
        header();
        if (kind_ == Kind::Ranked) {
            return ranked();
        }
        Scale x{series_.points.first().x, series_.points.first().x};
        Scale y{series_.points.first().y, series_.points.first().y};
        for (const auto& point : series_.points) {
            x.include(point.x);
            y.include(point.y);
        }
        if (kind_ == Kind::Bars) {
            y.include(0);
        }
        const auto area = axes(x, y);
        return plot(area, x, y);
    }

private:
    void text(const QRectF& box, const QString& value, Qt::Alignment alignment = Qt::AlignLeft) {
        const auto clipped = p_.fontMetrics().elidedText(value, Qt::ElideRight, static_cast<int>(box.width()));
        p_.setPen(colours_.text);
        p_.drawText(box, alignment | Qt::AlignVCenter, clipped);
    }

    void header() {
        const QRectF area(padding_, 0, bounds_.width() - 2 * padding_, line_);
        if (selected_ >= 0 && selected_ < count_) {
            text(area, pointText(series_, series_.points[selected_]));
        } else {
            const auto half = area.width() / 2;
            text(area.adjusted(0, 0, -half, 0), kind_ == Kind::Ranked ? series_.xName : series_.yName);
            text(area.adjusted(half, 0, 0, 0), kind_ == Kind::Ranked ? series_.yName : series_.xName, Qt::AlignRight);
        }
    }

    QList<QPointF> ranked() {
        constexpr double kLabelShare = 0.42;
        const auto labelWidth = bounds_.width() * kLabelShare;
        const auto valueWidth = std::min(bounds_.width() / 4, 1.0 * p_.fontMetrics().horizontalAdvance("000.00000"));
        const auto barWidth = std::max(1., bounds_.width() - labelWidth - valueWidth - 3 * padding_);
        const auto rowHeight = std::max(line_, (bounds_.height() - line_) / count_);
        double maximum = 0;
        for (const auto& point : series_.points) {
            maximum = std::max(maximum, point.y);
        }
        QList<QPointF> anchors;
        for (int i = 0; i < count_; ++i) {
            const auto top = line_ + rowHeight * i;
            if (top + rowHeight > bounds_.height()) {
                break;
            }
            const auto& point = series_.points[i];
            const auto width = point.y > 0 ? std::max(1., point.y / maximum * barWidth) : 0;
            if (selected_ == i) {
                p_.fillRect(QRectF(0, top, bounds_.width(), rowHeight), colours_.grid);
            }
            text({padding_, top, labelWidth - 2 * padding_, rowHeight}, point.label);
            text({bounds_.width() - valueWidth - padding_, top, valueWidth, rowHeight}, valueText(point.y), Qt::AlignRight);
            p_.fillRect(QRectF(labelWidth, top + rowHeight / 4, width, rowHeight / 2), colours_.accent);
            anchors.append({labelWidth + width, top + rowHeight / 2});
        }
        return anchors;
    }

    QRectF axes(Scale x, Scale y) {
        constexpr int kMaxTicks = 5;
        constexpr int kTickWidth = 90;
        const double height = bounds_.height() - 2 * line_ - padding_;
        const int horizontal = std::clamp(static_cast<int>(height / (line_ * 1.5)), 1, kMaxTicks);
        double labels = 0;
        for (int i = 0; i <= horizontal; ++i) {
            const auto value = std::lerp(y.low, y.high, static_cast<double>(i) / horizontal);
            labels = std::max(labels, p_.fontMetrics().horizontalAdvance(valueText(value)) + padding_ * 2.);
        }
        const auto margin = std::min(bounds_.width() / 3, labels);
        const auto right = std::min(bounds_.width() / 8, padding_ + p_.fontMetrics().horizontalAdvance(valueText(x.high)) / 2.);
        const auto area = bounds_.adjusted(margin, line_ + padding_, -right, -line_);
        for (int i = 0; i <= horizontal; ++i) {
            const double part = static_cast<double>(i) / horizontal;
            if (y.low == y.high && i > 0) {
                break;
            }
            const double top = y.low == y.high ? area.center().y() : area.bottom() - area.height() * part;
            text({0, top - line_ / 2, margin - padding_, line_}, valueText(std::lerp(y.low, y.high, part)), Qt::AlignRight);
            p_.setPen(colours_.grid);
            p_.drawLine(QPointF(area.left(), top), QPointF(area.right(), top));
        }
        const int ticks = std::clamp(static_cast<int>(area.width() / (kTickWidth * scale_)), 1, kMaxTicks);
        const bool ordinal = kind_ == Kind::Bars || series_.categorical;
        const int intervals = !ordinal && x.low == x.high ? 0 : std::min(ticks, count_ - 1);
        const double maxWidth = area.width() / std::max(1, intervals) - padding_;
        for (int i = 0; i <= intervals; ++i) {
            const double part = intervals ? static_cast<double>(i) / intervals : 0.5;
            const int index = qRound(part * (count_ - 1));
            const auto& point = series_.points[index];
            const QString label = series_.categorical ? point.label : valueText(ordinal ? point.x : std::lerp(x.low, x.high, part));
            const auto value = ordinal ? fraction(index, x) : part;
            const double width = std::min(maxWidth, p_.fontMetrics().horizontalAdvance(label) + 2.);
            const auto start = std::clamp(area.left() + area.width() * value - width / 2, 0., bounds_.right() - width);
            text({start, area.bottom(), width, line_}, label, Qt::AlignHCenter);
        }
        return area;
    }

    double fraction(int index, Scale x) const {
        return kind_ == Kind::Bars ? (index + 0.5) / count_ : x.fraction(series_.points[index].x);
    }

    QList<QPointF> plot(const QRectF& area, Scale x, Scale y) {
        constexpr double kBarShare = 0.7;
        constexpr double kRadius = 2.5;
        QList<QPointF> anchors;
        anchors.reserve(count_);
        const double width = std::max(1., area.width() / count_ * kBarShare);
        const double zero = kind_ == Kind::Bars ? area.bottom() - area.height() * y.fraction(0) : 0;
        QPainterPath path;
        p_.setRenderHint(QPainter::Antialiasing, kind_ != Kind::Bars);
        for (int i = 0; i < count_; ++i) {
            const auto& point = series_.points[i];
            QPointF pos(area.left() + area.width() * fraction(i, x), area.bottom() - area.height() * y.fraction(point.y));
            anchors.append(pos);
            if (kind_ == Kind::Line) {
                if (i == 0 || point.gap) {
                    path.moveTo(pos);
                } else {
                    path.lineTo(pos);
                }
            } else if (kind_ == Kind::Bars) {
                const auto top = std::min(zero, pos.y());
                p_.fillRect(QRectF(pos.x() - width / 2, top, width, std::max(1., std::abs(zero - pos.y()))), colours_.accent);
            }
        }
        p_.setPen(QPen(colours_.accent, 2));
        if (kind_ == Kind::Line) {
            p_.drawPath(path);
        }
        p_.setPen(Qt::NoPen);
        p_.setBrush(colours_.accent);
        if (kind_ != Kind::Bars) {
            for (int i = 0; i < count_; ++i) {
                const bool isolated = (i == 0 || series_.points[i].gap) && (i + 1 == count_ || series_.points[i + 1].gap);
                if (kind_ == Kind::Scatter || count_ < kMarkerLimit || isolated) {
                    p_.drawEllipse(anchors[i], kRadius * scale_, kRadius * scale_);
                }
            }
        }
        if (selected_ >= 0 && selected_ < count_) {
            p_.setPen(QPen(colours_.text, 2));
            p_.drawEllipse(anchors[selected_], 2 * kRadius * scale_, 2 * kRadius * scale_);
        }
        return anchors;
    }

    QPainter& p_;
    const ChartSeries& series_;
    Kind kind_;
    Colours colours_;
    int selected_;
    QRectF bounds_;
    double scale_;
    double padding_;
    double line_;
    int count_;
};

bool writeImage(const QString& path, const ChartSeries& series, Kind kind, Colours palette, QFont font,
                const std::atomic_bool& cancel) {
    if (cancel) {
        return false;
    }
    QImage image(kExportWidth, kExportHeight, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&image);
    font.setPixelSize(kExportFont);
    painter.setFont(font);
    Drawing(painter, series, kind, palette, -1).render();
    painter.end();
    QSaveFile file(path);
    return !cancel && file.open(QIODevice::WriteOnly) && image.save(&file, "PNG") && !cancel && file.commit();
}

}  // namespace

ChartView::ChartView(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumSize(scaled(kMinPlotWidth), scaled(kMinPlotHeight));
}

void ChartView::setSeries(ChartSeries series) {
    series_ = std::move(series);
    anchors_.clear();
    selected_ = -1;
    setAccessibleName(QStringLiteral("%1 / %2").arg(series_.yName, series_.xName));
    setAccessibleDescription({});
    update();
}

void ChartView::setKind(Kind kind) {
    kind_ = kind;
    anchors_.clear();
    select(-1);
    update();
}

void ChartView::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    anchors_ = Drawing(painter, series_, kind_, colours(palette()), selected_).render();
}

void ChartView::select(int point) {
    if (selected_ != point) {
        selected_ = point;
        setAccessibleDescription(point < 0 ? QString() : pointText(series_, series_.points[point]));
        update();
    }
}

int ChartView::nearest(const QPointF& position) const {
    int best = -1;
    double limit = kHitRadius * fontScale(fontMetrics().height());
    for (int i = 0; i < anchors_.size(); ++i) {
        const auto delta = position - anchors_[i];
        const auto distance = kind_ == Kind::Ranked ? std::abs(delta.y())
                              : kind_ == Kind::Bars ? std::abs(delta.x()) : std::hypot(delta.x(), delta.y());
        if (distance <= limit) {
            limit = distance;
            best = i;
        }
    }
    return best;
}

void ChartView::mouseMoveEvent(QMouseEvent* event) {
    select(nearest(event->position()));
}

void ChartView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        select(nearest(event->position()));
        if (selected_ >= 0) {
            emit pointActivated(series_.points[selected_].row);
        }
    }
}

void ChartView::leaveEvent(QEvent*) {
    select(-1);
}

void ChartView::keyPressEvent(QKeyEvent* event) {
    const auto last = static_cast<int>(anchors_.size()) - 1;
    if (last < 0) {
        return;
    }
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Up: select(std::max(0, selected_ - 1)); break;
    case Qt::Key_Right:
    case Qt::Key_Down: select(std::min(last, selected_ + 1)); break;
    case Qt::Key_Home: select(0); break;
    case Qt::Key_End: select(last); break;
    case Qt::Key_Enter:
    case Qt::Key_Return:
        if (selected_ >= 0 && selected_ <= last) {
            emit pointActivated(series_.points[selected_].row);
        }
        break;
    default: QWidget::keyPressEvent(event); break;
    }
}

void ChartView::savePng(const QString& path) {
    if (exporting_ || path.isEmpty() || series_.points.isEmpty()) {
        return;
    }
    exporting_ = true;
    auto* watcher = new QFutureWatcher<bool>(this);
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    const auto stop = [cancel] { cancel->store(true); };
    connect(watcher, &QObject::destroyed, stop);
    BackgroundTasks::instance().watch(watcher, tr("Export chart"), stop);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel] {
        watcher->deleteLater();
        exporting_ = false;
        emit exported(watcher->result() ? QString() : (cancel->load() ? tr("Cancelled") : tr("Cannot save the chart.")));
    });
    watcher->setFuture(QtConcurrent::run([path, series = series_, kind = kind_, palette = colours(palette()),
                                           face = font(), cancel] {
        return writeImage(path, series, kind, palette, face, *cancel);
    }));
}

}  // namespace je
