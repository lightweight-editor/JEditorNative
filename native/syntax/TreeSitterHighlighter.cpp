#include "syntax/TreeSitterHighlighter.h"

#include "syntax/SyntaxTree.h"

#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>

#include <algorithm>

namespace je {

TreeSitterHighlighter::TreeSitterHighlighter(QTextDocument* document, const SyntaxTree* tree,
                                             const HighlightQuery* query, const TokenFormats& formats)
    : QSyntaxHighlighter(document), tree_(tree), query_(query), formats_(formats) {
    connect(tree_, &SyntaxTree::rangeInvalidated, this, &TreeSitterHighlighter::onRangeInvalidated);
}

void TreeSitterHighlighter::setFormats(const TokenFormats& formats) {
    formats_ = formats;
    rehighlight();
}

void TreeSitterHighlighter::highlightBlock(const QString& text) {
    const int start = currentBlock().position();
    const int end = start + static_cast<int>(text.size());
    for (const HighlightSpan& span : query_->spans(tree_->tree(), tree_->text(), start, end)) {
        setFormat(span.start - start, span.end - span.start, formats_[static_cast<std::size_t>(span.style)]);
    }
}

void TreeSitterHighlighter::onRangeInvalidated(int start, int end) {
    const bool scheduled = pendingStart_ >= 0;
    pendingStart_ = scheduled ? std::min(pendingStart_, start) : start;
    pendingEnd_ = scheduled ? std::max(pendingEnd_, end) : end;
    if (!scheduled) {
        // 這時 Qt 還在處理這次編輯，等回到事件迴圈再上色
        // Qt is still processing this edit; colour once back in the event loop.
        QTimer::singleShot(0, this, &TreeSitterHighlighter::flushPending);
    }
}

void TreeSitterHighlighter::flushPending() {
    QTextDocument* doc = document();
    const int start = pendingStart_;
    const int end = pendingEnd_;
    pendingStart_ = -1;
    pendingEnd_ = -1;
    if (doc == nullptr || start < 0) {
        return;
    }
    QTextBlock block = doc->findBlock(start);
    const QTextBlock last = doc->findBlock(std::max(start, end - 1));
    while (block.isValid()) {
        rehighlightBlock(block);
        if (block == last) {
            break;
        }
        block = block.next();
    }
}

}  // namespace je
