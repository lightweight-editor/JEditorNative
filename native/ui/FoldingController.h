#pragma once

#include <algorithm>

#include "core/LspFeatures.h"

#include <QList>
#include <QObject>
#include <QSet>

#include <functional>

class QPainter;
class QRect;
class QTimer;

namespace je {

class CodeEditor;
struct DocumentChange;

/// 程式碼摺疊：算出可摺疊的區段（Python 用語法樹，其他用伺服器或縮排），在行號區畫標記，
/// 摺起時把區塊設為不可見。區段只在停止打字一下子之後重算，每個按鍵不多花成本。
/// Code folding: works out foldable regions (the syntax tree for Python, the server or indentation
/// otherwise), draws markers in the gutter and hides folded blocks. Regions are recomputed only once
/// typing pauses, so a keystroke costs nothing extra.
class FoldingController : public QObject {
    Q_OBJECT

public:
    /// 行號區裡摺疊標記那一欄以 16 像素行高設計的寬度；CodeEditor 依編輯器字型（含縮放）放大，不會更窄。
    /// The fold-marker column's width designed for a 16-pixel line; CodeEditor enlarges it with the editor
    /// font, zoom included, and never makes it narrower.
    static constexpr int kMarkerDesignWidth = 12;

    /// 非同步提供區段；沒有可用的來源時回傳 false / Supplies regions asynchronously; false when unavailable.
    using RangeProvider = std::function<bool(std::function<void(const QList<FoldRange>&)>)>;

    explicit FoldingController(CodeEditor* editor);

    void setRangeProvider(RangeProvider provider) { provider_ = std::move(provider); }
    void scheduleUpdate();
    /// 立即重算（測試與載入後用）/ Recompute now (tests and right after loading).
    void updateNow();
    void setRanges(const QList<FoldRange>& ranges);
    const QList<FoldRange>& ranges() const { return ranges_; }

    bool isFoldStart(int line) const;
    bool isFolded(int line) const { return folded_.contains(line); }
    bool hasFolds() const { return !folded_.isEmpty(); }
    /// 目前摺起來的區段起始行，給工作階段存檔用 / The start lines of folded regions, for saving the session.
    QList<int> foldedLines() const {
        QList<int> lines(folded_.cbegin(), folded_.cend());
        std::sort(lines.begin(), lines.end());
        return lines;
    }

    /// 把任意一段行收起來（PyCharm 的 Fold Selection）；文字一改就失效。
    /// Fold any run of lines (PyCharm's Fold Selection); it lapses on the next edit.
    void foldCustom(const FoldRange& range);
    void toggle(int line);
    void fold(int startLine);
    void unfold(int startLine);
    void foldAtCaret();
    void unfoldAtCaret();
    void foldAll();
    void unfoldAll();

    /// 在行號區的一格裡畫摺疊標記 / Draw the fold marker in one gutter cell.
    void paintMarker(QPainter& painter, int line, const QRect& cell) const;

private:
    void onChanged(const DocumentChange& change);
    void revealCaret();
    void unfoldContaining(int line);
    void applyVisibility();
    const FoldRange* innermostAt(int line) const;

    CodeEditor* editor_;
    QTimer* timer_;
    RangeProvider provider_;
    QList<FoldRange> ranges_;
    QList<FoldRange> customRanges_;
    QSet<int> folded_;
    bool hasHiddenBlocks_ = false;
};

}  // namespace je
