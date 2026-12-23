#include "syntax/TreeSitterHighlighter.h"

#include "syntax/SyntaxTree.h"

#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>

#include <algorithm>

namespace je {

TreeSitterHighlighter::TreeSitterHighlighter(QTextDocument* document, const SyntaxTree* tree,
                                             const HighlightQuery* query, const TokenFormats& formats)
    : SemanticHighlighter(document, formats), tree_(tree), query_(query) {
    connect(tree_, &SyntaxTree::rangeInvalidated, this, &TreeSitterHighlighter::onRangeInvalidated);
}

void TreeSitterHighlighter::highlightBlock(const QString& text) {
    const int start = currentBlock().position();
    const int end = start + static_cast<int>(text.size());
    LineStyles styles(static_cast<std::size_t>(text.size()), TokenStyle::None);
    for (const HighlightSpan& span : query_->spans(tree_->tree(), tree_->text(), start, end)) {
        std::fill(styles.begin() + (span.start - start), styles.begin() + (span.end - start), span.style);
    }
    applyStyles(styles);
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
