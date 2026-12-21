#include "ui/Minimap.h"

#include "core/MinimapLayout.h"
#include "ui/CodeEditor.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>

namespace je {

namespace {

constexpr int kWidth = 90;
constexpr int kMaxLinePixels = 3;
// 一行最多畫到這一欄，右邊界之外的文字擠在最右邊 / Bars stop at this column; longer text squeezes to the edge.
constexpr int kColumns = 120;
constexpr int kRefreshMs = 120;
constexpr int kBarAlpha = 110;
constexpr int kBandAlpha = 70;
constexpr int kMarkWidth = 3;
constexpr int kMaxMarks = 2000;
constexpr int kWheelStep = 120;
constexpr int kWheelLines = 3;

void markLine(QPainter& painter, int x, int line, double perLine, const QColor& color, int width) {
    const int height = std::max(2, static_cast<int>(perLine));
    painter.fillRect(QRect(x, minimap::topOf(line, perLine), width, height), color);
}

}  // namespace

Minimap::Minimap(CodeEditor* editor) : QWidget(editor), editor_(editor), refresh_(new QTimer(this)) {
    setCursor(Qt::PointingHandCursor);
    // 打字時合併重畫，捲動時立刻重畫 / Repaints merge while typing and happen at once while scrolling.
    refresh_->setSingleShot(true);
    refresh_->setInterval(kRefreshMs);
    connect(refresh_, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    connect(editor_->document(), &QTextDocument::contentsChanged, refresh_, qOverload<>(&QTimer::start));
    connect(editor_, &CodeEditor::markersChanged, refresh_, qOverload<>(&QTimer::start));
    connect(editor_->verticalScrollBar(), &QScrollBar::valueChanged, this, qOverload<>(&QWidget::update));
    editor_->setRightPanel(this);
}

QSize Minimap::sizeHint() const {
    return {scaled(kWidth), 0};
}

double Minimap::pixelsPerLine() const {
    return minimap::pixelsPerLine(editor_->document()->blockCount(), height(), kMaxLinePixels);
}

int Minimap::lineAtY(int y) const {
    return minimap::lineAt(y, editor_->document()->blockCount(), pixelsPerLine());
}

void Minimap::paintEvent(QPaintEvent* event) {
    QPainter painter(this);
    painter.fillRect(event->rect(), currentTheme().gutterBackground);
    const double perLine = pixelsPerLine();
    paintVisibleBand(painter, perLine);
    paintLines(painter, event->rect(), perLine);
    paintMarks(painter, perLine);
}

void Minimap::paintLines(QPainter& painter, const QRect& exposed, double perLine) const {
    QColor color = currentTheme().editorForeground;
    color.setAlpha(kBarAlpha);
    const QTextDocument* document = editor_->document();
    const int lines = document->blockCount();
    const double columnWidth = static_cast<double>(width() - kMarkWidth) / kColumns;
    const int barHeight = std::max(1, static_cast<int>(perLine) - (perLine >= kMaxLinePixels ? 1 : 0));
    // 一行一列地畫；行比像素多時每個像素列只取一行，所以畫的量只看高度不看檔案大小
    // One row per line; with more lines than pixels each pixel row samples one line, so the work follows the height,
    // not the file size.
    const int step = std::max(1, static_cast<int>(perLine));
    int previous = -1;
    for (int y = exposed.top() - exposed.top() % step; y <= exposed.bottom(); y += step) {
        const int line = minimap::lineAt(y, lines, perLine);
        if (line == previous || minimap::topOf(line, perLine) > exposed.bottom()) {
            continue;
        }
        previous = line;
        const minimap::Bar bar = minimap::barFor(document->findBlockByNumber(line).text(), editor_->indentWidth());
        if (bar.end <= bar.start) {
            continue;
        }
        const int left = static_cast<int>(std::min(bar.start, kColumns) * columnWidth);
        const int right = static_cast<int>(std::min(bar.end, kColumns) * columnWidth);
        painter.fillRect(QRect(left, minimap::topOf(line, perLine), std::max(1, right - left), barHeight), color);
    }
}

void Minimap::paintVisibleBand(QPainter& painter, double perLine) const {
    const QRect view = editor_->viewport()->rect();
    const int first = editor_->cursorForPosition(view.topLeft()).blockNumber();
    const int last = editor_->cursorForPosition(view.bottomLeft()).blockNumber();
    QColor band = currentTheme().selection;
    band.setAlpha(kBandAlpha);
    const int top = minimap::topOf(first, perLine);
    const int bottom = minimap::topOf(last + 1, perLine);
    painter.fillRect(QRect(0, top, width(), std::max(2, bottom - top)), band);
}

void Minimap::paintMarks(QPainter& painter, double perLine) const {
    const Theme& theme = currentTheme();
    const int right = width() - kMarkWidth;
    int count = 0;
    for (const LineChange& change : editor_->lineChanges()) {
        const QColor& color = change.kind == LineChangeKind::Added      ? theme.vcsAdded
                              : change.kind == LineChangeKind::Modified ? theme.vcsModified
                                                                        : theme.vcsDeleted;
        markLine(painter, 0, change.line, perLine, color, kMarkWidth);
        if (++count >= kMaxMarks) {
            break;
        }
    }
    count = 0;
    for (const int line : editor_->searchMatchLines()) {
        markLine(painter, right, line, perLine, theme.searchHit, kMarkWidth);
        if (++count >= kMaxMarks) {
            break;
        }
    }
    count = 0;
    for (const Diagnostic& diagnostic : editor_->diagnostics()) {
        const QColor& color = diagnostic.severity == DiagnosticSeverity::Error     ? theme.errorUnderline
                              : diagnostic.severity == DiagnosticSeverity::Warning ? theme.warningUnderline
                                                                                   : theme.infoUnderline;
        markLine(painter, right, diagnostic.range.start.line, perLine, color, kMarkWidth);
        if (++count >= kMaxMarks) {
            break;
        }
    }
}

void Minimap::scrollToY(int y) {
    // 點到的行放在畫面中間 / The clicked line goes to the middle of the view.
    const QTextBlock block = editor_->document()->findBlockByNumber(lineAtY(y));
    const int visible = std::max(1, editor_->viewport()->height() / std::max(1, editor_->fontMetrics().lineSpacing()));
    editor_->verticalScrollBar()->setValue(block.firstLineNumber() - visible / 2);
}

void Minimap::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        scrollToY(event->position().toPoint().y());
    }
}

void Minimap::mouseMoveEvent(QMouseEvent* event) {
    if ((event->buttons() & Qt::LeftButton) != 0) {
        scrollToY(event->position().toPoint().y());
    }
}

void Minimap::wheelEvent(QWheelEvent* event) {
    QScrollBar* bar = editor_->verticalScrollBar();
    bar->setValue(bar->value() - event->angleDelta().y() / kWheelStep * kWheelLines);
    event->accept();
}

}  // namespace je
