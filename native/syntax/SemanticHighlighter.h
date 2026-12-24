#pragma once

#include "core/SemanticTokens.h"
#include "syntax/HighlightQuery.h"

#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTimer>

#include <array>
#include <vector>

namespace je {

struct DocumentChange;

/// 存在期間上色的行合成一次變更。Qt 每重新上色一行就發出 contentsChanged，標示使用處、測試箭頭等都會跟著重算；
/// 幾萬行的檔案會因此忙上幾十秒。
/// Lines coloured while this exists count as one change. Qt emits contentsChanged for every line it colours again, and usage
/// marks, run arrows and others are worked out anew each time, which keeps a file of tens of thousands of lines busy for
/// tens of seconds.
class ColouringBatch {
public:
    explicit ColouringBatch(QTextDocument* document) : cursor_(document) { cursor_.beginEditBlock(); }
    ~ColouringBatch() { cursor_.endEditBlock(); }
    Q_DISABLE_COPY_MOVE(ColouringBatch)

private:
    QTextCursor cursor_;
};

/// 每個上色類別的字元格式 / The character format of each highlight category.
using TokenFormats = std::array<QTextCharFormat, static_cast<std::size_t>(TokenStyle::Count)>;

/// 所有上色器的共同基底：先照語法上色，再疊上語言伺服器的語意標記（哪個名稱是參數、類別、常數…）。
/// The common base of the highlighters: colours from syntax first, then lays the language server's semantic tokens over it
/// (which name is a parameter, a class, a constant…).
class SemanticHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    /// 一行裡每個字元的類別 / The category of every character in a line.
    using LineStyles = std::vector<TokenStyle>;

    SemanticHighlighter(QTextDocument* document, const TokenFormats& formats);

    void setFormats(const TokenFormats& formats);
    /// 換掉 [first, last] 各行的語意標記；有變的行分批重新上色。
    /// Replace the semantic tokens of lines [first, last]; lines that changed are coloured again in batches.
    void setSemanticTokens(int first, int last, const QList<SemanticToken>& tokens);
    void clearSemanticTokens();
    /// 接在 DocumentMirror::changed 上，比 Qt 重新上色早執行 / Connected to DocumentMirror::changed, which runs before Qt
    /// colours the edited lines.
    virtual void textChanged(const DocumentChange& change);

protected:
    /// 把語意標記疊到這一行的語法類別上，再套用格式 / Lay the semantic tokens over a line's syntax categories and apply the formats.
    void applyStyles(LineStyles& styles);
    /// 配色變了，整份重新上色 / The colours changed: colour the whole document again.
    virtual void repaintAll() { rehighlight(); }
    bool hasSemanticTokens() const { return !semantic_.isEmpty(); }

private:
    void repaintBatch();

    TokenFormats formats_;
    SemanticTokenMap semantic_;
    QList<int> pending_;
    QTimer repaint_;
};

}  // namespace je
