#pragma once

#include <QPlainTextEdit>
#include <QSet>

namespace je {

class CodeVisionLayout final : public QPlainTextDocumentLayout {
public:
    using QPlainTextDocumentLayout::QPlainTextDocumentLayout;

    void setHeaders(const QSet<int>& lines, int height);
    QRectF blockBoundingRect(const QTextBlock& block) const override;

private:
    QSet<int> lines_;
    int height_ = 0;
};

}  // namespace je
