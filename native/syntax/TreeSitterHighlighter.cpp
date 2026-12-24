#include "syntax/TreeSitterHighlighter.h"

#include "syntax/SyntaxTree.h"

#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>

#include <algorithm>
#include <utility>

namespace je {

namespace {

// 這個行數以內整份一次上色，畫面不會先出現沒有顏色的文字 / Up to this many lines everything is coloured at once, so text never
// appears without its colours first.
constexpr int kLinesAtOnce = 1000;
constexpr int kTurnMs = 8;

}  // namespace

TreeSitterHighlighter::TreeSitterHighlighter(QTextDocument* document, const SyntaxTree* tree,
                                             const HighlightQuery* query, const TokenFormats& formats)
    : SemanticHighlighter(document, formats), tree_(tree), query_(query) {
    connect(tree_, &SyntaxTree::rangeInvalidated, this, &TreeSitterHighlighter::onRangeInvalidated);
    batches_.setSingleShot(true);
    batches_.setInterval(0);
    connect(&batches_, &QTimer::timeout, this, &TreeSitterHighlighter::colourWaiting);
}

bool TreeSitterHighlighter::turnIsOver() {
    if (document()->blockCount() <= kLinesAtOnce) {
        return false;
    }
    if (!inTurn_) {
        inTurn_ = true;
        turn_.start();
        QTimer::singleShot(0, this, [this] { inTurn_ = false; });
    }
    return turn_.elapsed() >= kTurnMs;
}

void TreeSitterHighlighter::wait(int line) {
    firstWaiting_ = firstWaiting_ < 0 ? line : std::min(firstWaiting_, line);
    lastWaiting_ = std::max(lastWaiting_, line);
    if (!batches_.isActive()) {
        batches_.start();
    }
}

void TreeSitterHighlighter::colourWaiting() {
    if (document() == nullptr || firstWaiting_ < 0) {
        return;
    }
    const int last = std::exchange(lastWaiting_, -1);
    QTextBlock block = document()->findBlockByNumber(std::exchange(firstWaiting_, -1));
    const ColouringBatch batch(document());
    while (block.isValid() && block.blockNumber() <= last && !turnIsOver()) {
        rehighlightBlock(block);
        block = block.next();
    }
    if (block.isValid() && block.blockNumber() <= last) {
        wait(block.blockNumber());
        wait(last);
    }
}

// 等著上色的行跟著編輯移動 / Waiting lines move with edits.
void TreeSitterHighlighter::textChanged(const DocumentChange& change) {
    SemanticHighlighter::textChanged(change);
    if (firstWaiting_ < 0) {
        return;
    }
    const int moved = change.newEnd.row - change.oldEnd.row;
    firstWaiting_ = change.oldEnd.row < firstWaiting_ ? firstWaiting_ + moved : std::min(firstWaiting_, change.start.row);
    lastWaiting_ = std::max(lastWaiting_ + moved, change.newEnd.row);
}

void TreeSitterHighlighter::highlightBlock(const QString& text) {
    if (tree_->isParsing() && tree_->tree() == nullptr) {
        return;  // 第一次剖析完會通知整份重新上色 / The end of the first parse asks for the whole document again.
    }
    if (turnIsOver()) {
        wait(currentBlock().blockNumber());
        return;
    }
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
    const ColouringBatch batch(doc);
    while (block.isValid()) {
        if (turnIsOver()) {
            wait(block.blockNumber());
            wait(last.blockNumber());
            break;
        }
        rehighlightBlock(block);
        if (block == last) {
            break;
        }
        block = block.next();
    }
}

}  // namespace je
