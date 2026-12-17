#pragma once

#include "syntax/HighlightQuery.h"

#include <QSyntaxHighlighter>
#include <QTextCharFormat>

#include <array>

namespace je {

class SyntaxTree;

/// 每個上色類別的字元格式 / The character format of each highlight category.
using TokenFormats = std::array<QTextCharFormat, static_cast<std::size_t>(TokenStyle::Count)>;

/// 依 Tree-sitter 語法樹上色的 QSyntaxHighlighter。
/// A QSyntaxHighlighter that colours from a Tree-sitter syntax tree.
///
/// Qt recolours the edited blocks itself; ranges the tree reports as changed elsewhere (a string
/// opened above, say) are recoloured once control returns to the event loop.
class TreeSitterHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    TreeSitterHighlighter(QTextDocument* document, const SyntaxTree* tree, const HighlightQuery* query,
                          const TokenFormats& formats);

    void setFormats(const TokenFormats& formats);

protected:
    void highlightBlock(const QString& text) override;

private:
    void onRangeInvalidated(int start, int end);
    void flushPending();

    const SyntaxTree* tree_;
    const HighlightQuery* query_;
    TokenFormats formats_;
    int pendingStart_ = -1;
    int pendingEnd_ = -1;
};

}  // namespace je
