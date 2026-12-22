#include "ui/DiagramPanel.h"

#include "core/BackgroundTasks.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace je {

namespace {

constexpr double kPadding = 8;
constexpr double kMinBoxWidth = 120;
constexpr double kMaxBoxWidth = 360;
constexpr double kHorizontalGap = 40;
// 跨層箭頭在中間層佔的寬度 / The width an edge takes in each layer it crosses.
constexpr double kWaypointWidth = 8;
constexpr double kBackEdgeOffset = 14;
constexpr double kVerticalGap = 70;
constexpr double kMargin = 24;
constexpr double kArrowSize = 10;
// 箭頭兩翼與中線的夾角 / The angle between each arrow wing and its axis.
constexpr double kArrowSpread = std::numbers::pi / 7;
constexpr double kZoomStep = 1.25;
constexpr double kMinZoom = 0.25;
constexpr double kMaxZoom = 3.0;
constexpr int kMaxListedMembers = 12;
// 匯出圖片用兩倍解析度，貼到文件時仍然清楚 / Export at twice the resolution so the picture stays sharp in documents.
constexpr double kExportScale = 2.0;
constexpr qsizetype kMaxExportPixels = 64LL * 1024 * 1024;
// 上面的間距以這個行高設計；字型較大時等比放大，方塊才放得下文字而不被截斷。
// The spacings above were designed for this line height; larger fonts enlarge them so boxes still fit their text.
constexpr double kDesignLineHeight = 16.0;

QFont boldFont(const QFont& font) {
    QFont bold = font;
    bold.setBold(true);
    return bold;
}

// 從 to 往 from 方向畫箭頭：繼承是實線加空心三角形，相依（匯入）是虛線加開放箭頭，與 UML 相同
// An arrow at to, pointing away from from. Inheritance is a solid line with a hollow triangle; a dependency
// (import) is a dashed line with an open head, as in UML.
void paintArrow(QPainter& painter, QPointF from, QPointF to, const QColor& fill, bool dependency, double size) {
    const double angle = std::atan2(from.y() - to.y(), from.x() - to.x());
    const QPointF left = to + QPointF(std::cos(angle + kArrowSpread), std::sin(angle + kArrowSpread)) * size;
    const QPointF right = to + QPointF(std::cos(angle - kArrowSpread), std::sin(angle - kArrowSpread)) * size;
    const QPen solid = painter.pen();
    if (dependency) {
        QPen dashed = solid;
        dashed.setStyle(Qt::DashLine);
        painter.setPen(dashed);
        painter.drawLine(from, to);
        painter.setPen(solid);
        painter.drawLine(to, left);
        painter.drawLine(to, right);
        return;
    }
    QPainterPath head;
    head.moveTo(to);
    head.lineTo(left);
    head.lineTo(right);
    head.closeSubpath();
    const QPointF base = to + QPointF(std::cos(angle), std::sin(angle)) * size * std::cos(kArrowSpread);
    painter.drawLine(from, base);
    painter.fillPath(head, fill);
    painter.drawPath(head);
}

// 調色盤的 AlternateBase 可能半透明；疊在 Base 上算出不透明色，方塊才不會透出後面的箭頭
// AlternateBase may be translucent. Composite it over Base so boxes are opaque and hide the arrows behind them.
QColor opaqueOver(const QColor& over, const QColor& under) {
    const double alpha = over.alphaF();
    const auto mix = [alpha](double top, double bottom) { return top * alpha + bottom * (1 - alpha); };
    return QColor::fromRgbF(static_cast<float>(mix(over.redF(), under.redF())), static_cast<float>(mix(over.greenF(), under.greenF())),
                            static_cast<float>(mix(over.blueF(), under.blueF())));
}

QStringList directoryFiles(const QString& file, bool folder) {
    if (!folder) {
        return {file};
    }
    const QDir dir = QFileInfo(file).absoluteDir();
    QStringList files;
    for (const QString& name : dir.entryList({QStringLiteral("*.py"), QStringLiteral("*.pyi")}, QDir::Files, QDir::Name)) {
        files.append(dir.filePath(name));
    }
    return files;
}

}  // namespace

DiagramCanvas::DiagramCanvas(QWidget* parent) : QWidget(parent) {
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::Base);
}

void DiagramCanvas::setDiagram(ClassDiagram diagram) {
    drawing_.diagram = std::move(diagram);
    drawing_.font = font();
    drawing_.layout();
    setZoom(zoom_);
}

void DiagramCanvas::setZoom(double zoom) {
    zoom_ = std::clamp(zoom, kMinZoom, kMaxZoom);
    setFixedSize((drawing_.scene * zoom_).toSize());
    update();
}

QRectF DiagramCanvas::boxOf(int id) const {
    return id >= 0 && id < drawing_.boxes.size() ? drawing_.boxes.at(id) : QRectF();
}

DiagramDrawing DiagramCanvas::drawing() const {
    // 調色盤與字型取畫布現在的值，和畫面上看到的一樣 / The canvas's current palette and font, as on screen.
    DiagramDrawing copy = drawing_;
    copy.palette = palette();
    copy.font = font();
    return copy;
}

QList<QStringList> DiagramDrawing::sectionsOf(int id) const {
    const auto& entry = diagram.classes.at(id);
    if (entry.file.isEmpty()) {
        return {};
    }
    const auto clipped = [](const QStringList& members) {
        QStringList lines = members.mid(0, kMaxListedMembers);
        if (members.size() > kMaxListedMembers) {
            // translate() 可在任何執行緒呼叫 / translate() may be called from any thread.
            lines.append(DiagramCanvas::tr("… %n more", nullptr, static_cast<int>(members.size() - kMaxListedMembers)));
        }
        return lines;
    };
    return {clipped(entry.fields), clipped(entry.methods)};
}

double DiagramDrawing::lineHeight() const {
    return std::max(QFontMetricsF(font).lineSpacing(), QFontMetricsF(boldFont(font)).lineSpacing());
}

double DiagramDrawing::metric(double designPixels) const {
    // 只放大不縮小：小字型時維持原本的版面 / Only enlarge, so small fonts keep the original layout.
    return designPixels * std::max(1.0, QFontMetricsF(font).height() / kDesignLineHeight);
}

// 名稱列，加上欄位與方法兩格（外部類別沒有）；空的格子仍留一點高度，像 UML 一樣看得出分隔
// The name row plus the field and method compartments (none for external classes). An empty
// compartment keeps a little height so the split stays visible, as in UML.
QSizeF DiagramDrawing::boxSize(int id) const {
    const QFontMetricsF plain(font);
    const double padding = metric(kPadding);
    double width = QFontMetricsF(boldFont(font)).horizontalAdvance(diagram.classes.at(id).name);
    double height = lineHeight() + 2 * padding;
    for (const QStringList& section : sectionsOf(id)) {
        for (const QString& line : section) {
            width = std::max(width, plain.horizontalAdvance(line));
        }
        height += section.size() * lineHeight() + padding;
    }
    return {std::clamp(width + 2 * padding, metric(kMinBoxWidth), metric(kMaxBoxWidth)), height};
}

// 一層裡的一格：類別方塊，或跨層箭頭經過的中繼點（id 為 -1）
// One slot of a layer: a class box, or a waypoint of an edge that crosses the layer (id is -1).
struct DiagramSlot {
    int id = -1;
    int edge = -1;
};

namespace {

QList<QList<DiagramSlot>> slotRows(const ClassDiagram& diagram, const QList<QList<int>>& layers) {
    QHash<int, int> layerOf;
    QList<QList<DiagramSlot>> rows(layers.size());
    for (int index = 0; index < layers.size(); ++index) {
        for (const int id : layers[index]) {
            layerOf.insert(id, index);
            rows[index].append({id, -1});
        }
    }
    for (int edge = 0; edge < diagram.edges.size(); ++edge) {
        const int parent = layerOf.value(diagram.edges[edge].second);
        for (int layer = parent + 1; layer < layerOf.value(diagram.edges[edge].first); ++layer) {
            rows[layer].append({-1, edge});
        }
    }
    return rows;
}

}  // namespace

void DiagramDrawing::layout() {
    const auto rows = slotRows(diagram, diagramLayers(diagram));
    boxes = QList<QRectF>(diagram.classes.size());
    routes = QList<QList<QPointF>>(diagram.edges.size());
    QList<double> widths;
    double widest = 0;
    const double gap = metric(kHorizontalGap);
    for (const auto& row : rows) {
        double width = 0;
        for (const auto& slot : row) {
            if (slot.id >= 0) {
                boxes[slot.id] = QRectF(QPointF(), boxSize(slot.id));
            }
            width += (slot.id >= 0 ? boxes[slot.id].width() : metric(kWaypointWidth)) + (width > 0 ? gap : 0);
        }
        widths.append(width);
        widest = std::max(widest, width);
    }
    const double margin = metric(kMargin);
    const double vertical = metric(kVerticalGap);
    double y = margin;
    for (int index = 0; index < rows.size(); ++index) {
        y += placeRow(rows[index], margin + (widest - widths[index]) / 2, y) + vertical;
    }
    scene = QSizeF(widest + 2 * margin, std::max(margin * 2, y - vertical + margin));
}

// 依序擺放一層，回傳這層的高度；中繼點從上緣到下緣各記一點，箭頭沿這條線穿過
// Place one layer and return its height. A waypoint records the layer's top and bottom, and the arrow passes along it.
double DiagramDrawing::placeRow(const QList<DiagramSlot>& row, double x, double y) {
    double tallest = 0;
    QList<std::pair<int, double>> waypoints;
    const double gap = metric(kHorizontalGap);
    const double waypoint = metric(kWaypointWidth);
    for (const auto& slot : row) {
        if (slot.id >= 0) {
            boxes[slot.id].moveTo(x, y);
            tallest = std::max(tallest, boxes[slot.id].height());
            x += boxes[slot.id].width() + gap;
        } else {
            waypoints.append({slot.edge, x + waypoint / 2});
            x += waypoint + gap;
        }
    }
    for (const auto& [edge, center] : std::as_const(waypoints)) {
        routes[edge].append({QPointF(center, y), QPointF(center, y + tallest)});
    }
    return tallest;
}

void DiagramDrawing::paintBox(QPainter& painter, int id) const {
    const QRectF box = boxes.at(id);
    const auto& entry = diagram.classes.at(id);
    const bool external = entry.file.isEmpty();
    const QColor base = palette.color(QPalette::Base);
    const QColor fill = external ? base : opaqueOver(palette.color(QPalette::AlternateBase), base);
    painter.setPen(QPen(palette.color(QPalette::Mid), 1, external ? Qt::DashLine : Qt::SolidLine));
    painter.setBrush(fill);
    painter.drawRect(box);
    const double padding = metric(kPadding);
    const double textWidth = box.width() - 2 * padding;
    const double height = lineHeight();
    double y = box.top() + padding;
    painter.setPen(palette.color(QPalette::Text));
    painter.setFont(boldFont(font));
    painter.drawText(QRectF(box.left() + padding, y, textWidth, height), Qt::AlignHCenter | Qt::AlignVCenter,
                     QFontMetricsF(painter.font()).elidedText(entry.name, Qt::ElideRight, textWidth));
    painter.setFont(font);
    const QFontMetricsF plain(font);
    y += height + padding;
    for (const QStringList& section : sectionsOf(id)) {
        painter.setPen(palette.color(QPalette::Mid));
        painter.drawLine(QPointF(box.left(), y), QPointF(box.right(), y));
        painter.setPen(palette.color(QPalette::Text));
        y += padding / 2;
        for (const QString& line : section) {
            painter.drawText(QRectF(box.left() + padding, y, textWidth, height), Qt::AlignLeft | Qt::AlignVCenter,
                             plain.elidedText(line, Qt::ElideRight, textWidth));
            y += height;
        }
        y += padding / 2;
    }
}

// 子類別上緣 → 中繼點（由下往上）→ 父類別下緣；箭頭畫在父類別那端。循環繼承時父類別不在上方，就連到中心。
// Child top → waypoints, bottom to top → parent bottom, with the arrowhead at the parent. In a cycle the
// parent is not above, so the edge joins the centres.
void DiagramDrawing::paintEdge(QPainter& painter, int edge) const {
    const auto& [child, parent] = diagram.edges.at(edge);
    const QRectF from = boxes.at(child);
    const QRectF to = boxes.at(parent);
    const bool dependency = diagram.kind == ClassDiagram::Kind::Modules;
    const QColor fill = palette.color(QPalette::Base);
    const double arrow = metric(kArrowSize);
    if (from.top() <= to.bottom()) {
        // 循環（例如互相匯入）時箭頭往下；往右錯開，才不會和反方向的箭頭疊在一起
        // In a cycle, such as mutual imports, the arrow points down. It is shifted right so it never
        // overlaps the arrow going the other way.
        const double offset = metric(kBackEdgeOffset);
        paintArrow(painter, QPointF(from.center().x() + offset, from.bottom()),
                   QPointF(to.center().x() + offset, to.top()), fill, dependency, arrow);
        return;
    }
    QList<QPointF> points{QPointF(from.center().x(), from.top())};
    const auto& route = routes.at(edge);
    for (auto it = route.crbegin(); it != route.crend(); ++it) {
        points.append(*it);
    }
    const QPen solid = painter.pen();
    QPen line = solid;
    line.setStyle(dependency ? Qt::DashLine : Qt::SolidLine);
    painter.setPen(line);
    for (int i = 0; i + 1 < points.size(); ++i) {
        painter.drawLine(points[i], points[i + 1]);
    }
    painter.setPen(solid);
    paintArrow(painter, points.last(), QPointF(to.center().x(), to.bottom()), fill, dependency, arrow);
}

void DiagramDrawing::paint(QPainter& painter) const {
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(palette.color(QPalette::Text), 1));
    for (int edge = 0; edge < diagram.edges.size(); ++edge) {
        paintEdge(painter, edge);
    }
    for (int id = 0; id < boxes.size(); ++id) {
        paintBox(painter, id);
    }
}

QSize DiagramDrawing::exportSize() const {
    const QSize size = (scene * kExportScale).toSize();
    if (size.isEmpty() || static_cast<qsizetype>(size.width()) * size.height() > kMaxExportPixels) {
        return {};
    }
    return size;
}

QImage DiagramDrawing::toImage() const {
    const QSize size = exportSize();
    if (size.isEmpty()) {
        return {};
    }
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(palette.color(QPalette::Base));
    QPainter painter(&image);
    painter.scale(kExportScale, kExportScale);
    paint(painter);
    return image;
}

void DiagramCanvas::paintEvent(QPaintEvent*) {
    // 用畫布現在的調色盤與字型，換佈景主題後不必重新排版也畫對顏色
    // Use the canvas's current palette and font, so a theme change paints right without a new layout.
    drawing_.palette = palette();
    drawing_.font = font();
    QPainter painter(this);
    painter.scale(zoom_, zoom_);
    drawing_.paint(painter);
}

void DiagramCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
    const QPointF point = event->position() / zoom_;
    for (int id = 0; id < drawing_.boxes.size(); ++id) {
        const auto& entry = drawing_.diagram.classes.at(id);
        if (drawing_.boxes.at(id).contains(point) && !entry.file.isEmpty()) {
            emit classActivated(entry.file, entry.line, entry.column);
            return;
        }
    }
    QWidget::mouseDoubleClickEvent(event);
}

DiagramPanel::DiagramPanel(QWidget* parent)
    : QWidget(parent), kind_(new QComboBox(this)), scope_(new QComboBox(this)), summary_(new QLabel(this)), scroll_(new QScrollArea(this)),
      canvas_(new DiagramCanvas) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    bar->setSpacing(toolBarSpacing());
    kind_->addItems({tr("Classes"), tr("Module imports")});
    scope_->addItems({tr("Current file"), tr("Current folder")});
    bar->addWidget(kind_);
    bar->addWidget(scope_);
    bar->addWidget(summary_, 1);
    const auto button = [this, bar](const QString& text, auto slot) {
        auto* tool = new QToolButton(this);
        tool->setText(text);
        bar->addWidget(tool);
        connect(tool, &QToolButton::clicked, this, slot);
    };
    button(tr("Zoom Out"), [this] { canvas_->setZoom(canvas_->zoom() / kZoomStep); });
    button(tr("Actual Size"), [this] { canvas_->setZoom(1.0); });
    button(tr("Zoom In"), [this] { canvas_->setZoom(canvas_->zoom() * kZoomStep); });
    button(tr("Refresh"), [this] { refresh(); });
    button(tr("Save as PNG…"), [this] { saveImage(); });
    scroll_->setWidget(canvas_);
    scroll_->setAlignment(Qt::AlignCenter);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(scroll_);
    connect(scope_, &QComboBox::currentIndexChanged, this, &DiagramPanel::refresh);
    connect(kind_, &QComboBox::currentIndexChanged, this, &DiagramPanel::refresh);
    connect(canvas_, &DiagramCanvas::classActivated, this, &DiagramPanel::classActivated);
}

DiagramPanel::~DiagramPanel() {
    cancel();
}

void DiagramPanel::cancel() {
    if (cancel_) {
        cancel_->store(true);
        cancel_.reset();
    }
}

void DiagramPanel::showFor(const QString& file, const QHash<QString, QString>& buffers) {
    file_ = file;
    buffers_ = buffers;
    refresh();
}

void DiagramPanel::refresh() {
    cancel();
    if (file_.isEmpty()) {
        return;
    }
    summary_->setText(tr("Reading classes…"));
    const auto token = cancel_ = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<ClassDiagram>(this);
    BackgroundTasks::instance().watch(watcher, tr("Building class diagram…"), [token] { token->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token] {
        watcher->deleteLater();
        if (cancel_ != token) {
            return;
        }
        cancel_.reset();
        if (token->load()) {
            summary_->setText(tr("Cancelled"));
            return;
        }
        auto diagram = watcher->future().takeResult();
        const int count = static_cast<int>(std::count_if(diagram.classes.cbegin(), diagram.classes.cend(),
                                                         [](const DiagramClass& entry) { return !entry.file.isEmpty(); }));
        if (diagram.kind == ClassDiagram::Kind::Modules) {
            summary_->setText(diagram.limited ? tr("%n module(s), diagram truncated", nullptr, count)
                                              : tr("%n module(s)", nullptr, count));
        } else {
            summary_->setText(diagram.limited ? tr("%n class(es), diagram truncated", nullptr, count)
                                              : tr("%n class(es)", nullptr, count));
        }
        canvas_->setDiagram(std::move(diagram));
    });
    const bool modules = kind_->currentIndex() == 1;
    const bool folder = scope_->currentIndex() == 1;
    watcher->setFuture(QtConcurrent::run([file = file_, modules, folder, buffers = buffers_, token] {
        // 單一檔案的模組圖要看同資料夾的其他模組，才找得到它匯入誰、誰匯入它
        // A single file's module diagram reads its folder, to find what it imports and what imports it.
        return modules ? pythonModuleDiagram(directoryFiles(file, true), folder ? QString() : file, buffers, *token)
                       : pythonClassDiagram(directoryFiles(file, folder), buffers, *token);
    }));
}

void DiagramPanel::saveImage() {
    // 最大 64 MP 的圖在工作執行緒上畫：這裡只複製排好的資料、調色盤與字型
    // An image of up to 64 MP is painted on the worker; only the laid-out data, palette and font are copied here.
    DiagramDrawing drawing = canvas_->drawing();
    if (drawing.exportSize().isEmpty()) {
        emit message(tr("There is no diagram to save, or it is too large."));
        return;
    }
    const QString target = QFileDialog::getSaveFileName(
        this, tr("Save Diagram"), QFileInfo(file_).absoluteDir().filePath(QFileInfo(file_).completeBaseName() + ".png"),
        tr("PNG images (*.png)"));
    if (target.isEmpty()) {
        return;
    }
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, target] {
        watcher->deleteLater();
        emit message(watcher->result() ? tr("Diagram saved to %1").arg(QDir::toNativeSeparators(target))
                                       : tr("The diagram could not be saved."));
    });
    watcher->setFuture(QtConcurrent::run([drawing = std::move(drawing), target] {
        const QImage image = drawing.toImage();
        if (image.isNull()) {
            return false;
        }
        QSaveFile file(target);
        return file.open(QIODevice::WriteOnly) && image.save(&file, "PNG") && file.commit();
    }));
}

}  // namespace je
