#pragma once

#include "core/VtScreen.h"

#include <QAbstractScrollArea>
#include <QColor>
#include <QFont>
#include <QProcessEnvironment>
#include <QStringDecoder>
#include <QStringList>

#include <array>
#include <compare>

class QTimer;

namespace je {

class PtyProcess;

/// 一個終端機：在 ConPTY 裡跑殼層，用 VtScreen 解析輸出並自己畫格子。
/// One terminal: runs a shell in ConPTY, parses its output with VtScreen and paints the cells itself.
///
/// 只有畫面變了才重畫，而且合併到一個計時器裡；游標不閃爍，閒置時完全不用 CPU。
/// Repaints happen only when something changed, coalesced through one timer; the cursor does not
/// blink, so an idle terminal uses no CPU at all.
class TerminalWidget : public QAbstractScrollArea {
    Q_OBJECT

public:
    explicit TerminalWidget(QWidget* parent = nullptr);
    ~TerminalWidget() override;

    /// 啟動程式；元件還沒有大小時，等第一次排版好再啟動，終端機大小才會對。
    /// Start the program; before the widget has a size, starting waits for the first layout so the
    /// terminal gets the right size.
    void start(const QStringList& command, const QString& workingDirectory, const QProcessEnvironment& environment);
    bool isRunning() const;
    /// 把文字當成鍵盤輸入送給程式（Python Console 執行選取的程式碼用）/ Send text to the program as typed input.
    void sendText(const QString& text);
    QString title() const;

    void copySelection();
    void paste();

signals:
    void titleChanged(const QString& title);
    void finished(int exitCode);
    void locationActivated(const QString& path, int line, int column);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    bool focusNextPrevChild(bool next) override;

private:
    /// 選取的端點：行號含已丟棄的回捲行，輸出繼續捲動時仍指著同一段文字。
    /// A selection end: the line counts dropped scrollback, so it stays on the same text as output scrolls.
    struct TextPoint {
        qint64 line = 0;
        int column = 0;
        auto operator<=>(const TextPoint&) const = default;
    };
    struct CellColors {
        QColor foreground;
        QColor background;
    };

    void startPending();
    void onData(const QByteArray& bytes);
    void onFinished(int exitCode);
    void feed(const QString& text);
    void scheduleRepaint();
    void repaintDirty();
    void updateScrollBar(bool stickToBottom);
    bool atBottom() const;
    void scrollToBottom();
    void sendInput(const QByteArray& bytes);
    bool handleClipboardKey(const QKeyEvent* event);
    bool keepsIdeShortcut(const QKeyEvent* event) const;
    void updateGridSize();
    /// 字型或縮放改變：重算格子大小 / The font or zoom changed: recompute the cell size.
    void applyFont();
    /// 主題改變：16 色跟著配色的深淺換 / The theme changed: the 16 colours follow the scheme's light or dark.
    void applyPalette();

    void paintLine(QPainter& painter, int lineIndex, int y) const;
    void paintBackgrounds(QPainter& painter, const TermLine& line, qint64 absoluteLine, int y) const;
    void paintText(QPainter& painter, const TermLine& line, qint64 absoluteLine, int y) const;
    void paintCursor(QPainter& painter) const;
    CellColors colorsFor(const TermCell& cell, bool selected) const;
    QColor color(TermColor color, bool foreground, bool bold) const;
    const QFont& fontFor(quint8 flags) const;

    TextPoint pointAt(const QPoint& position, bool roundToNearest) const;
    bool isSelected(qint64 absoluteLine, int column) const;
    bool hasSelection() const { return selectionAnchor_ != selectionCaret_; }
    void clearSelection();
    void selectWordAt(const TextPoint& point);
    bool activateLocation(const TextPoint& point);
    QRect cursorRect() const;

    VtScreen screen_;
    PtyProcess* pty_;
    QTimer* repaintTimer_;
    QStringDecoder decoder_{QStringDecoder::Utf8};
    std::array<QFont, 4> fonts_;
    std::array<QColor, 16> palette_;
    int cellWidth_ = 1;
    int cellHeight_ = 1;
    int ascent_ = 0;
    int lastCursorRow_ = 0;

    QStringList pendingCommand_;
    QString workingDirectory_;
    QProcessEnvironment environment_;
    bool started_ = false;
    QString fallbackTitle_;

    TextPoint selectionAnchor_;
    TextPoint selectionCaret_;
    bool selecting_ = false;
};

}  // namespace je
