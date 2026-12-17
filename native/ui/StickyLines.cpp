#include "ui/StickyLines.h"

#include "ui/CodeEditor.h"
#include "ui/EditorScopes.h"
#include "ui/Theme.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QTimer>

namespace je {

namespace {

constexpr int kRefreshDelayMs = 30;

}  // namespace

StickyLines::StickyLines(CodeEditor* editor, int limit)
    : QWidget(editor), editor_(editor), timer_(new QTimer(this)), limit_(limit) {
    setCursor(Qt::PointingHandCursor);
    hide();
    timer_->setSingleShot(true);
    timer_->setInterval(kRefreshDelayMs);
    connect(timer_, &QTimer::timeout, this, &StickyLines::refreshNow);
    connect(editor_->verticalScrollBar(), &QScrollBar::valueChanged, timer_, qOverload<>(&QTimer::start));
    connect(editor_->document(), &QTextDocument::contentsChanged, timer_, qOverload<>(&QTimer::start));
}

void StickyLines::setLimit(int limit) {
    limit_ = limit;
    refreshNow();
}

QList<int> StickyLines::headersFor(int line) const {
    QList<int> headers;
    for (const ScopeHeader& header : editorScopeChain(editor_, line)) {
        if (header.line < line) {
            headers.append(header.line);
        }
    }
    return headers;
}

void StickyLines::refreshNow() {
    if (limit_ <= 0) {
        lines_.clear();
        hide();
        return;
    }
    const int first = editor_->firstVisibleBlock().blockNumber();
    // 固定行本身會蓋住頂端幾行，所以要看的是被蓋住後第一個看得到的那一行
    // The sticky lines cover the top few lines themselves, so what counts is the first line still visible below them.
    QList<int> headers = headersFor(first);
    if (!headers.isEmpty()) {
        headers = headersFor(first + static_cast<int>(std::min<qsizetype>(headers.size(), limit_)));
    }
    if (headers.size() > limit_) {
        headers = headers.mid(headers.size() - limit_);
    }
    // 蓋住行號區與文字區的頂端，行號也一起畫，才不會和底下的行號對不起來
    // Cover the top of both the gutter and the text, line numbers included, so they never disagree
    // with the numbers underneath.
    const QRect text = editor_->viewport()->geometry();
    const int left = editor_->contentsRect().left();
    const QRect area(left, text.top(), text.right() + 1 - left,
                     editor_->fontMetrics().height() * static_cast<int>(headers.size()) + 1);
    if (headers != lines_ || (!headers.isEmpty() && geometry() != area)) {
        lines_ = headers;
        setGeometry(area);
        setVisible(!lines_.isEmpty());
        raise();
        update();
    }
}

void StickyLines::paintEvent(QPaintEvent*) {
    const Theme& theme = currentTheme();
    QPainter painter(this);
    painter.fillRect(rect(), theme.editorBackground);
    const int lineHeight = editor_->fontMetrics().height();
    const int gutter = editor_->viewport()->geometry().left() - editor_->contentsRect().left();
    painter.fillRect(0, 0, gutter, height(), theme.gutterBackground);
    const qreal left = gutter + editor_->contentOffset().x() + editor_->document()->documentMargin();
    for (qsizetype i = 0; i < lines_.size(); ++i) {
        painter.setPen(theme.lineNumber);
        painter.setFont(editor_->font());
        painter.drawText(QRect(0, static_cast<int>(i) * lineHeight, editor_->runColumnLeft(), lineHeight),
                         Qt::AlignRight | Qt::AlignVCenter, QString::number(lines_[i] + 1));
        const QTextBlock block = editor_->document()->findBlockByNumber(lines_[i]);
        if (block.isValid() && block.layout() != nullptr) {
            // 直接畫那一行的排版，連上色一起 / Draw the line's own layout, colours included.
            painter.save();
            painter.setClipRect(QRect(gutter, static_cast<int>(i) * lineHeight, width() - gutter, lineHeight));
            block.layout()->draw(&painter, QPointF(left, static_cast<qreal>(i * lineHeight)));
            painter.restore();
        }
    }
    painter.setPen(theme.lineNumber);
    painter.drawLine(0, height() - 1, width(), height() - 1);
}

void StickyLines::mousePressEvent(QMouseEvent* event) {
    const int index = static_cast<int>(event->position().y()) / std::max(1, editor_->fontMetrics().height());
    if (index >= 0 && index < lines_.size()) {
        editor_->goTo({lines_[index], 0});
    }
}

void StickyLines::wheelEvent(QWheelEvent* event) {
    // 滾輪交給編輯器捲動 / The wheel scrolls the editor underneath.
    QApplication::sendEvent(editor_->viewport(), event);
}

}  // namespace je
