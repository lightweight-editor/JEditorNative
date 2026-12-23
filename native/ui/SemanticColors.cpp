#include "ui/SemanticColors.h"

#include "core/SemanticTokens.h"
#include "syntax/DocumentMirror.h"
#include "syntax/SemanticHighlighter.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"

#include <QScrollBar>
#include <QTextBlock>

namespace je {

namespace {

constexpr int kRequestDelayMs = 300;
constexpr int kFullDocumentLines = 5000;
// 可見範圍上下多要一點，捲一小段不必馬上再問 / A margin around the visible lines, so short scrolls need no new request.
constexpr int kLineMargin = 60;

}  // namespace

SemanticColors::SemanticColors(CodeEditor* editor, EditorLsp* lsp)
    : QObject(editor), editor_(editor), lsp_(lsp), fullDocumentLines_(kFullDocumentLines) {
    timer_.setSingleShot(true);
    timer_.setInterval(kRequestDelayMs);
    connect(&timer_, &QTimer::timeout, this, &SemanticColors::requestNow);
    const auto schedule = [this] {
        if (enabled_) {
            timer_.start();
        }
    };
    connect(editor->mirror(), &DocumentMirror::changed, this, schedule);
    connect(editor->mirror(), &DocumentMirror::reset, this, schedule);
    connect(lsp, &EditorLsp::sessionChanged, this, schedule);
    connect(editor->verticalScrollBar(), &QScrollBar::valueChanged, this, [this, schedule] {
        if (editor_->document()->blockCount() > fullDocumentLines_) {
            schedule();
        }
    });
    schedule();
}

void SemanticColors::setEnabled(bool enabled) {
    if (enabled == enabled_) {
        return;
    }
    enabled_ = enabled;
    if (enabled) {
        timer_.start();
    } else {
        timer_.stop();
        if (SemanticHighlighter* highlighter = editor_->highlighter()) {
            highlighter->clearSemanticTokens();
        }
    }
}

void SemanticColors::requestNow() {
    SemanticHighlighter* highlighter = editor_->highlighter();
    if (!enabled_ || !lsp_ || highlighter == nullptr) {
        return;
    }
    const SemanticLegend legend = parseSemanticLegend(lsp_->serverCapabilities());
    if (!legend.isValid()) {
        return;
    }
    const int lineCount = editor_->document()->blockCount();
    const bool full = legend.full && (lineCount <= fullDocumentLines_ || !legend.range);
    int first = 0;
    int last = lineCount - 1;
    QJsonObject params{{"textDocument", lsp_->textDocumentId()}};
    if (!full) {
        const int visible = editor_->viewport()->height() / std::max(1, editor_->fontMetrics().height());
        first = std::max(0, editor_->firstVisibleBlock().blockNumber() - kLineMargin);
        last = std::min(lineCount - 1, first + visible + 2 * kLineMargin);
        params.insert("range", toJson(LspRange{{first, 0}, {last + 1, 0}}));
    }
    const int revision = editor_->mirror()->revision();
    lsp_->sendRequest(full ? QStringLiteral("textDocument/semanticTokens/full") : QStringLiteral("textDocument/semanticTokens/range"),
                      params, QStringLiteral("semanticTokensProvider"),
                      [self = QPointer(this), target = QPointer(highlighter), legend, first, last, revision](const QJsonValue& result) {
        // 回應到之前又改過文字：位置已經過時，停下來後會再要一次 / Edited again before the answer: the positions are stale,
        // and another request follows once typing pauses.
        if (self && self->enabled_ && target && result.isObject() && self->editor_->mirror()->revision() == revision) {
            target->setSemanticTokens(first, last, decodeSemanticTokens(result, legend));
        }
    });
}

}  // namespace je
