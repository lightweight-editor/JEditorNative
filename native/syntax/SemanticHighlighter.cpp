#include "syntax/SemanticHighlighter.h"

#include "syntax/DocumentMirror.h"

#include <QTextBlock>
#include <QTextDocument>

#include <algorithm>

namespace je {

namespace {

constexpr int kLinesPerBatch = 200;

TokenStyle styleFor(SemanticKind kind) {
    switch (kind) {
    case SemanticKind::Type:
        return TokenStyle::Type;
    case SemanticKind::Function:
        return TokenStyle::Function;
    case SemanticKind::Property:
        return TokenStyle::Property;
    case SemanticKind::Parameter:
        return TokenStyle::Parameter;
    case SemanticKind::Variable:
        return TokenStyle::Variable;
    case SemanticKind::Constant:
        return TokenStyle::Constant;
    case SemanticKind::ConstantBuiltin:
        return TokenStyle::ConstantBuiltin;
    case SemanticKind::Self:
        return TokenStyle::VariableBuiltin;
    case SemanticKind::Decorator:
        return TokenStyle::Decorator;
    case SemanticKind::None:
        break;
    }
    return TokenStyle::None;
}

// 語法已經確定的（字串、註解、內建名稱…）不改，只補上語法猜不準的名稱
// What syntax is sure about (strings, comments, built-in names…) stays; only names it has to guess are replaced.
bool mayReplace(TokenStyle style) {
    switch (style) {
    case TokenStyle::None:
    case TokenStyle::Variable:
    case TokenStyle::Function:
    case TokenStyle::Constant:
    case TokenStyle::Type:
    case TokenStyle::Property:
    case TokenStyle::Parameter:
        return true;
    default:
        return false;
    }
}

}  // namespace

SemanticHighlighter::SemanticHighlighter(QTextDocument* document, const TokenFormats& formats)
    : QSyntaxHighlighter(document), formats_(formats) {
    repaint_.setSingleShot(true);
    repaint_.setInterval(0);
    connect(&repaint_, &QTimer::timeout, this, &SemanticHighlighter::repaintBatch);
}

void SemanticHighlighter::setFormats(const TokenFormats& formats) {
    formats_ = formats;
    repaintAll();
}

void SemanticHighlighter::setSemanticTokens(int first, int last, const QList<SemanticToken>& tokens) {
    const QList<int> changed = semantic_.replace(first, last, tokens);
    if (changed.isEmpty()) {
        return;
    }
    pending_ += changed;
    std::sort(pending_.begin(), pending_.end());
    pending_.erase(std::unique(pending_.begin(), pending_.end()), pending_.end());
    repaintBatch();
}

void SemanticHighlighter::clearSemanticTokens() {
    if (hasSemanticTokens()) {
        semantic_.clear();
        pending_.clear();
        repaintAll();
    }
}

void SemanticHighlighter::textChanged(const DocumentChange& change) {
    semantic_.applyEdit({change.start.row, change.start.column}, {change.oldEnd.row, change.oldEnd.column},
                        {change.newEnd.row, change.newEnd.column});
    const int moved = change.newEnd.row - change.oldEnd.row;
    if (moved != 0) {
        for (int& line : pending_) {
            line += line > change.oldEnd.row ? moved : 0;
        }
    }
}

void SemanticHighlighter::repaintBatch() {
    const qsizetype count = std::min<qsizetype>(kLinesPerBatch, pending_.size());
    const QList<int> lines = pending_.first(count);
    pending_.remove(0, count);
    const ColouringBatch batch(document());
    for (const int line : lines) {
        if (const QTextBlock block = document()->findBlockByNumber(line); block.isValid()) {
            rehighlightBlock(block);
        }
    }
    if (!pending_.isEmpty()) {
        repaint_.start();
    }
}

void SemanticHighlighter::applyStyles(LineStyles& styles) {
    for (const SemanticToken& token : semantic_.line(currentBlock().blockNumber())) {
        const TokenStyle style = styleFor(token.kind);
        const std::size_t end = std::min(styles.size(), static_cast<std::size_t>(token.start) + static_cast<std::size_t>(token.length));
        for (auto i = static_cast<std::size_t>(token.start); i < end; ++i) {
            styles[i] = mayReplace(styles[i]) ? style : styles[i];
        }
    }
    for (std::size_t start = 0; start < styles.size();) {
        const TokenStyle style = styles[start];
        std::size_t end = start + 1;
        while (end < styles.size() && styles[end] == style) {
            ++end;
        }
        if (style != TokenStyle::None) {
            setFormat(static_cast<int>(start), static_cast<int>(end - start), formats_[static_cast<std::size_t>(style)]);
        }
        start = end;
    }
}

}  // namespace je
