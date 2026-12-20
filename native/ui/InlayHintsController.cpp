#include "ui/InlayHintsController.h"

#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QTimer>

namespace je {

namespace {

constexpr int kRequestDelayMs = 300;
// 可見範圍上下多要一點，捲一小段不必馬上再問 / A margin around the visible lines, so short scrolls need no new request.
constexpr int kLineMargin = 20;
// 以 16 像素行高設計，畫的時候經 scaled() 換算 / Designed at a 16-pixel line height and scaled when painting.
constexpr int kHintGap = 12;
constexpr int kHintPadding = 4;
constexpr int kHintInset = 1;
constexpr qreal kCornerRadius = 3.0;
constexpr int kSmallerFont = 1;

}  // namespace

InlayHintsController::InlayHintsController(CodeEditor* editor, EditorLsp* lsp)
    : QObject(editor), editor_(editor), lsp_(lsp), timer_(new QTimer(this)) {
    timer_->setSingleShot(true);
    timer_->setInterval(kRequestDelayMs);
    connect(timer_, &QTimer::timeout, this, &InlayHintsController::requestNow);
    connect(editor_->verticalScrollBar(), &QScrollBar::valueChanged, this, &InlayHintsController::scheduleRequest);
    // 文字改了，舊的位置就不對：先清掉，停下來再要 / After an edit the old positions are wrong: clear, then ask again.
    connect(editor_->document(), &QTextDocument::contentsChanged, this, [this] {
        ++generation_;
        if (!lineTexts_.isEmpty()) {
            hints_.clear();
            lineTexts_.clear();
            editor_->viewport()->update();
        }
        scheduleRequest();
    });
    scheduleRequest();
}

void InlayHintsController::setOptions(bool enabled, bool types, bool parameters) {
    enabled_ = enabled;
    types_ = types;
    parameters_ = parameters;
    onHints(enabled_ ? hints_ : QList<InlayHint>());
    if (enabled_) {
        scheduleRequest();
    }
}

void InlayHintsController::scheduleRequest() {
    if (enabled_ && lsp_ != nullptr) {
        timer_->start();
    }
}

void InlayHintsController::requestNow() {
    if (!enabled_ || lsp_ == nullptr) {
        return;
    }
    const int first = std::max(0, editor_->firstVisibleBlock().blockNumber() - kLineMargin);
    const int visibleLines = editor_->viewport()->height() / std::max(1, editor_->fontMetrics().height());
    const int last = std::min(editor_->document()->blockCount() - 1, first + visibleLines + 2 * kLineMargin);
    QJsonObject params{{"textDocument", lsp_->textDocumentId()},
                       {"range", toJson(LspRange{{first, 0}, {last + 1, 0}})}};
    const int generation = generation_;
    const QPointer<InlayHintsController> self(this);
    lsp_->sendRequest("textDocument/inlayHint", params, "inlayHintProvider", [self, generation](const QJsonValue& result) {
        // 回應到之前又改過文字：位置已經過時，丟掉 / Edited again before the answer: the positions are stale.
        if (self != nullptr && generation == self->generation_) {
            self->onHints(parseInlayHints(result));
        }
    });
}

void InlayHintsController::onHints(const QList<InlayHint>& hints) {
    hints_ = hints;
    QHash<int, QList<InlayHint>> byLine;
    for (const InlayHint& hint : hints_) {
        byLine[hint.position.line].append(hint);
    }
    lineTexts_.clear();
    for (auto it = byLine.cbegin(); it != byLine.cend(); ++it) {
        const QString text = inlayLineText(it.value(), types_, parameters_);
        if (!text.isEmpty()) {
            lineTexts_.insert(it.key(), text);
        }
    }
    editor_->viewport()->update();
}

QFont InlayHintsController::hintFont(const QFont& editorFont) {
    QFont font = editorFont;
    font.setPointSize(std::max(1, font.pointSize() - kSmallerFont));
    font.setItalic(true);
    return font;
}

int InlayHintsController::lineEndWidth(int line) const {
    const auto it = lineTexts_.constFind(line);
    if (!enabled_ || it == lineTexts_.cend()) {
        return 0;
    }
    const QFontMetrics metrics(hintFont(editor_->font()));
    return scaled(kHintGap) + metrics.horizontalAdvance(it.value()) + 2 * scaled(kHintPadding);
}

void InlayHintsController::paint(QPainter& painter) const {
    if (!enabled_ || lineTexts_.isEmpty()) {
        return;
    }
    const Theme& theme = currentTheme();
    const QFont font = hintFont(editor_->font());
    painter.setFont(font);
    const QFontMetrics metrics(font);
    const int height = editor_->viewport()->height();
    const int gap = scaled(kHintGap);
    const int padding = scaled(kHintPadding);
    const int inset = scaled(kHintInset);
    for (QTextBlock block = editor_->firstVisibleBlock(); block.isValid(); block = block.next()) {
        const QRectF bounds = editor_->blockBoundingGeometry(block).translated(editor_->contentOffset());
        if (bounds.top() > height) {
            break;
        }
        const auto it = lineTexts_.constFind(block.blockNumber());
        if (it == lineTexts_.cend() || !block.isVisible() || block.layout()->lineCount() == 0) {
            continue;
        }
        const qreal x = bounds.left() + block.layout()->lineAt(0).naturalTextWidth() + gap;
        const qreal y = bounds.top() + block.layout()->lineAt(0).position().y();
        const QRectF box(x, y + inset, metrics.horizontalAdvance(it.value()) + 2 * padding,
                         editor_->fontMetrics().height() - 2 * inset);
        painter.setPen(Qt::NoPen);
        painter.setBrush(theme.currentLine);
        painter.drawRoundedRect(box, kCornerRadius, kCornerRadius);
        painter.setPen(theme.mutedForeground);
        painter.drawText(box, Qt::AlignCenter, it.value());
    }
}

}  // namespace je
