#pragma once

#include "syntax/HighlightQuery.h"
#include "syntax/SemanticHighlighter.h"

#include <QElapsedTimer>
#include <QTimer>

namespace je {

class SyntaxTree;

/// 依 Tree-sitter 語法樹上色的 QSyntaxHighlighter。
/// A QSyntaxHighlighter that colours from a Tree-sitter syntax tree.
///
/// Qt recolours the edited blocks itself; ranges the tree reports as changed elsewhere (a string
/// opened above, say) are recoloured once control returns to the event loop.
///
/// 行數多的文件一次只上色幾毫秒，其餘的行記下來分批做，開檔與大範圍貼上時畫面才不會停住。
/// In a document with many lines each turn of the event loop colours for a few milliseconds only. The remaining lines are
/// noted and done in batches, so opening a file or pasting a large block never freezes the window.
class TreeSitterHighlighter : public SemanticHighlighter {
    Q_OBJECT

public:
    TreeSitterHighlighter(QTextDocument* document, const SyntaxTree* tree, const HighlightQuery* query,
                          const TokenFormats& formats);

    void textChanged(const DocumentChange& change) override;
    /// 還有行等著上色 / Lines are still waiting for their colours.
    bool isColouring() const { return firstWaiting_ >= 0; }

protected:
    void highlightBlock(const QString& text) override;

private:
    void onRangeInvalidated(int start, int end);
    void flushPending();
    bool turnIsOver();
    void wait(int line);
    void colourWaiting();

    const SyntaxTree* tree_;
    const HighlightQuery* query_;
    int pendingStart_ = -1;
    int pendingEnd_ = -1;
    int firstWaiting_ = -1;
    int lastWaiting_ = -1;
    bool inTurn_ = false;
    QElapsedTimer turn_;
    QTimer batches_;
};

}  // namespace je
