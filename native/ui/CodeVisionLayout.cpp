#include "ui/CodeVisionLayout.h"

#include <QTextBlock>
#include <QTextLayout>

namespace je {

void CodeVisionLayout::setHeaders(const QSet<int>& lines, int height) {
    if (lines_ == lines && height_ == height) {
        return;
    }
    lines_ = lines;
    height_ = height;
    emit documentSizeChanged(documentSize());
    requestUpdate();
}

QRectF CodeVisionLayout::blockBoundingRect(const QTextBlock& block) const {
    auto bounds = QPlainTextDocumentLayout::blockBoundingRect(block);
    if (!block.isValid() || !block.isVisible() || block.layout()->lineCount() == 0) {
        return bounds;
    }
    // Qt 會重建行版面。用差值保留提示空間，避免累加、插入空白行或改動復原紀錄。
    // Qt recreates line layouts. Apply only the remaining offset to avoid accumulating gaps or editing undo history.
    const qreal target = lines_.contains(block.blockNumber()) ? height_ : 0;
    QTextLayout* layout = block.layout();
    const qreal offset = target - layout->lineAt(0).position().y();
    if (!qFuzzyIsNull(offset)) {
        for (int i = 0; i < layout->lineCount(); ++i) {
            auto line = layout->lineAt(i);
            line.setPosition(line.position() + QPointF(0, offset));
        }
        bounds.setHeight(bounds.height() + offset);
    }
    return bounds;
}

}  // namespace je
