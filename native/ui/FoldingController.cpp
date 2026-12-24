#include "ui/FoldingController.h"

#include "core/BreakpointStore.h"
#include "syntax/DocumentMirror.h"
#include "syntax/SyntaxOutline.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/Theme.h"

#include <QPainter>
#include <QPointer>
#include <QTextBlock>
#include <QTimer>

#include <algorithm>

namespace je {

namespace {

// 停止打字多久之後重算摺疊區段 / How long after typing stops the regions are recomputed.
constexpr int kUpdateDelayMs = 400;
// 三角形佔標記格的比例（原本 12 像素的格子畫 8 像素），格子隨字型變大時一起變大
// The triangle's share of the marker cell (8 pixels in the original 12-pixel cell), so it grows with the cell.
constexpr qreal kMarkerRatio = 2.0 / 3.0;
constexpr qreal kHalf = 0.5;

}  // namespace

FoldingController::FoldingController(CodeEditor* editor) : QObject(editor), editor_(editor), timer_(new QTimer(this)) {
    timer_->setSingleShot(true);
    timer_->setInterval(kUpdateDelayMs);
    connect(timer_, &QTimer::timeout, this, [this] {
        const SyntaxTree* tree = editor_->syntaxTree();
        if (tree != nullptr && tree->isParsing()) {
            timer_->start();  // 等剖析做完，不在這裡一次做完 / Wait for the parser rather than finishing its work here.
        } else {
            updateNow();
        }
    });
    connect(editor_->mirror(), &DocumentMirror::changed, this, &FoldingController::onChanged);
    connect(editor_->mirror(), &DocumentMirror::reset, this, [this] {
        folded_.clear();
        applyVisibility();
        scheduleUpdate();
    });
    connect(editor_, &QPlainTextEdit::cursorPositionChanged, this, &FoldingController::revealCaret);
}

void FoldingController::scheduleUpdate() {
    timer_->start();
}

void FoldingController::updateNow() {
    timer_->stop();
    if (editor_->isLargeFile()) {
        return;
    }
    SyntaxTree* tree = editor_->syntaxTree();
    if (tree != nullptr && tree->completeTree() != nullptr) {
        setRanges(syntaxFoldRanges(tree->tree()));
        return;
    }
    const QPointer<FoldingController> self(this);
    if (provider_ && provider_([self](const QList<FoldRange>& ranges) {
            if (self != nullptr) {
                self->setRanges(ranges);
            }
        })) {
        return;
    }
    setRanges(indentationFoldRanges(editor_->currentText()));
}

void FoldingController::setRanges(const QList<FoldRange>& ranges) {
    // PyCharm 的 # region … # endregion 也能摺疊 / PyCharm's # region … # endregion folds too.
    QList<FoldRange> all = ranges + customRanges_;
    for (const NamedRegion& region : customRegions(editor_->currentText())) {
        all.append(region.range);
    }
    ranges_ = normalizeFoldRanges(all);
    // 不再是區段開頭的摺疊（例如函式被刪掉）就展開 / A fold whose region vanished (a deleted function) opens.
    const qsizetype before = folded_.size();
    folded_.removeIf([this](int line) { return !isFoldStart(line); });
    if (folded_.size() != before || hasHiddenBlocks_) {
        applyVisibility();
    }
    editor_->update();
}

void FoldingController::foldCustom(const FoldRange& range) {
    if (range.endLine <= range.startLine) {
        return;
    }
    customRanges_.append(range);
    setRanges(ranges_);
    fold(range.startLine);
}

bool FoldingController::isFoldStart(int line) const {
    const auto it = std::lower_bound(ranges_.cbegin(), ranges_.cend(), line,
                                     [](const FoldRange& range, int value) { return range.startLine < value; });
    return it != ranges_.cend() && it->startLine == line;
}

const FoldRange* FoldingController::innermostAt(int line) const {
    const FoldRange* best = nullptr;
    for (const FoldRange& range : ranges_) {
        if (range.startLine > line) {
            break;
        }
        if (range.endLine >= line && (best == nullptr || range.startLine >= best->startLine)) {
            best = &range;
        }
    }
    return best;
}

void FoldingController::toggle(int line) {
    if (folded_.contains(line)) {
        unfold(line);
    } else {
        fold(line);
    }
}

void FoldingController::fold(int startLine) {
    if (!isFoldStart(startLine) || folded_.contains(startLine)) {
        return;
    }
    folded_.insert(startLine);
    // 游標在要收起的範圍裡時先移到開頭那一行，免得它停在看不見的地方
    // A caret inside the region moves to its first line first, so it never sits out of sight.
    const auto range = std::find_if(ranges_.cbegin(), ranges_.cend(), [startLine](const FoldRange& r) { return r.startLine == startLine; });
    QTextCursor cursor = editor_->textCursor();
    if (cursor.blockNumber() > startLine && cursor.blockNumber() <= range->endLine) {
        cursor.setPosition(editor_->document()->findBlockByNumber(startLine).position());
        cursor.movePosition(QTextCursor::EndOfBlock);
        editor_->setTextCursor(cursor);
    }
    applyVisibility();
}

void FoldingController::unfold(int startLine) {
    if (folded_.remove(startLine)) {
        applyVisibility();
    }
}

void FoldingController::foldAtCaret() {
    const int line = editor_->textCursor().blockNumber();
    // 最內層還沒摺起的區段 / The innermost region not folded yet.
    const FoldRange* target = nullptr;
    for (const FoldRange& range : ranges_) {
        if (range.startLine > line) {
            break;
        }
        if (range.endLine >= line && !folded_.contains(range.startLine)) {
            target = &range;
        }
    }
    if (target != nullptr) {
        fold(target->startLine);
    }
}

void FoldingController::unfoldAtCaret() {
    const int line = editor_->textCursor().blockNumber();
    if (folded_.contains(line)) {
        unfold(line);
    } else if (const FoldRange* range = innermostAt(line)) {
        unfold(range->startLine);
    }
}

void FoldingController::foldAll() {
    // 像 PyCharm 的 Collapse All：每個區段都收起，外層展開後裡面的仍是收起的
    // Like PyCharm's Collapse All: every region folds, so inner ones stay folded once the outer opens.
    for (const FoldRange& range : ranges_) {
        folded_.insert(range.startLine);
    }
    QTextCursor cursor = editor_->textCursor();
    if (const FoldRange* outer = innermostAt(cursor.blockNumber())) {
        int top = outer->startLine;
        for (const FoldRange& range : ranges_) {
            if (range.startLine < top && range.endLine >= cursor.blockNumber()) {
                top = range.startLine;
            }
        }
        cursor.setPosition(editor_->document()->findBlockByNumber(top).position());
        editor_->setTextCursor(cursor);
    }
    applyVisibility();
}

void FoldingController::unfoldAll() {
    if (!folded_.isEmpty()) {
        folded_.clear();
        applyVisibility();
    }
}

void FoldingController::applyVisibility() {
    QList<FoldRange> active;
    for (const FoldRange& range : ranges_) {
        if (folded_.contains(range.startLine)) {
            active.append(range);
        }
    }
    QTextDocument* document = editor_->document();
    int firstChanged = -1;
    int lastChanged = -1;
    int hideEnd = -1;
    qsizetype next = 0;
    for (QTextBlock block = document->firstBlock(); block.isValid(); block = block.next()) {
        const int line = block.blockNumber();
        while (next < active.size() && active[next].startLine < line) {
            hideEnd = std::max(hideEnd, active[next].endLine);
            ++next;
        }
        const bool visible = line > hideEnd;
        if (block.isVisible() != visible) {
            block.setVisible(visible);
            // 不可見的區塊不佔行，捲軸與版面才會跟著縮 / Hidden blocks take no lines, so layout and scroll bar shrink.
            block.setLineCount(visible ? std::max(1, block.layout()->lineCount()) : 0);
            firstChanged = firstChanged < 0 ? block.position() : firstChanged;
            lastChanged = block.position() + block.length();
        }
    }
    hasHiddenBlocks_ = !active.isEmpty();
    if (firstChanged >= 0) {
        document->markContentsDirty(firstChanged, lastChanged - firstChanged);
        editor_->ensureCursorVisible();
    }
    editor_->viewport()->update();
    editor_->update();
}

void FoldingController::onChanged(const DocumentChange& change) {
    // 自訂的摺疊區段跟著文字移動，頭或尾被刪掉就作廢 / Custom regions follow the text and lapse when an end is deleted.
    if (!customRanges_.isEmpty()) {
        const LineEdit edit{change.start.row, change.start.column, change.oldEnd.row, change.newEnd.row,
                            change.removedText.isEmpty()};
        QList<FoldRange> kept;
        for (const FoldRange& range : std::as_const(customRanges_)) {
            const int start = shiftLine(range.startLine, edit);
            const int end = shiftLine(range.endLine, edit);
            if (start >= 0 && end > start) {
                kept.append({start, end});
            }
        }
        customRanges_ = kept;
    }
    // 在收起的範圍裡編輯（例如取代全部）先展開那裡 / Editing inside a folded region opens it first.
    if (hasHiddenBlocks_) {
        const QTextBlock block = editor_->document()->findBlock(change.position);
        if (block.isValid() && !block.isVisible()) {
            unfoldContaining(block.blockNumber());
        }
    }
    if (!folded_.isEmpty()) {
        const LineEdit edit{change.start.row, change.start.column, change.oldEnd.row, change.newEnd.row,
                            change.removedText.isEmpty()};
        const QList<int> shifted = shiftBreakpointLines(QList<int>(folded_.cbegin(), folded_.cend()), edit);
        folded_ = QSet<int>(shifted.cbegin(), shifted.cend());
    }
    scheduleUpdate();
}

void FoldingController::revealCaret() {
    if (!hasHiddenBlocks_) {
        return;
    }
    const QTextBlock block = editor_->textCursor().block();
    if (!block.isVisible()) {
        unfoldContaining(block.blockNumber());
    }
}

void FoldingController::unfoldContaining(int line) {
    bool changed = false;
    for (const FoldRange& range : ranges_) {
        if (range.startLine < line && range.endLine >= line && folded_.remove(range.startLine)) {
            changed = true;
        }
    }
    if (changed) {
        applyVisibility();
    }
}

void FoldingController::paintMarker(QPainter& painter, int line, const QRect& cell) const {
    if (!isFoldStart(line)) {
        return;
    }
    // 收起是向右的三角形，展開是向下的 / A right-pointing triangle when folded, a down-pointing one when open.
    const QPointF centre(cell.left() + cell.width() * kHalf, cell.top() + cell.height() * kHalf);
    const qreal half = std::min(cell.width(), cell.height()) * kMarkerRatio * kHalf;
    QPolygonF triangle;
    if (folded_.contains(line)) {
        triangle << QPointF(centre.x() - half * kHalf, centre.y() - half) << QPointF(centre.x() + half * kHalf, centre.y())
                 << QPointF(centre.x() - half * kHalf, centre.y() + half);
    } else {
        triangle << QPointF(centre.x() - half, centre.y() - half * kHalf) << QPointF(centre.x() + half, centre.y() - half * kHalf)
                 << QPointF(centre.x(), centre.y() + half * kHalf);
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(darkTheme().lineNumber);
    painter.drawPolygon(triangle);
    painter.restore();
}

}  // namespace je
