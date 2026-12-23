#pragma once

#include "syntax/HighlightQuery.h"
#include "syntax/SemanticHighlighter.h"

namespace je {

class SyntaxTree;

/// 依 Tree-sitter 語法樹上色的 QSyntaxHighlighter。
/// A QSyntaxHighlighter that colours from a Tree-sitter syntax tree.
///
/// Qt recolours the edited blocks itself; ranges the tree reports as changed elsewhere (a string
/// opened above, say) are recoloured once control returns to the event loop.
class TreeSitterHighlighter : public SemanticHighlighter {
    Q_OBJECT

public:
    TreeSitterHighlighter(QTextDocument* document, const SyntaxTree* tree, const HighlightQuery* query,
                          const TokenFormats& formats);

protected:
    void highlightBlock(const QString& text) override;

private:
    void onRangeInvalidated(int start, int end);
    void flushPending();

    const SyntaxTree* tree_;
    const HighlightQuery* query_;
    int pendingStart_ = -1;
    int pendingEnd_ = -1;
};

}  // namespace je
