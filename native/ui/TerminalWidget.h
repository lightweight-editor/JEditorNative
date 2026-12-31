#pragma once

#include "core/VtScreen.h"

#include <QAbstractScrollArea>
#include <QColor>
#include <QFont>
#include <QProcessEnvironment>
#include <QPointer>
#include <QStringList>

#include <array>
#include <compare>
#include <memory>
#include <optional>

class QLabel;

namespace je {

class PtyProcess;

/// 一個終端機：在 ConPTY 裡跑殼層，用 VtScreen 解析輸出並自己畫格子。
/// One terminal: runs a shell in ConPTY, parses its output with VtScreen and paints the cells itself.
///
/// 背景解析後只重畫變更的列，閒置時不啟動計時器。
/// Repaint only changed rows after background parsing. Idle terminals run no timers.
class TerminalWidget : public QAbstractScrollArea {
    Q_OBJECT

public:
    explicit TerminalWidget(QWidget* parent = nullptr);
    ~TerminalWidget() override;

    /// 啟動程式；元件還沒有大小時，等第一次排版好再啟動，終端機大小才會對。
    /// Start the program; before the widget has a size, starting waits for the first layout so the
    /// terminal gets the right size.
    void start(const std::optional<QStringList>& command, const QString& workingDirectory,
               const QProcessEnvironment& environment);
    /// 看得見才知道大小，所以 start 之後要等到顯示才真的啟動；快被別的分頁蓋住時可以提早呼叫
    /// The size is known only while it is visible, so after start the program waits until then. Can be called early, before another tab covers it.
    void startPending();
    bool isRunning() const;
    qint64 processId() const;
    /// 把文字當成鍵盤輸入送給程式（Python Console 執行選取的程式碼用）/ Send text to the program as typed input.
    void sendText(const QString& text);
    /// 貼上文字但不送出。程式不支援貼上模式時什麼都不做並回傳 false，免得換行被當成執行。
    /// Paste text without submitting it. When the program has no paste mode, nothing happens and it returns false, since line
    /// breaks would run as commands.
    bool offerText(const QString& text);
    /// 貼上文字並送出，用在編輯器自己的輸入框；不能貼上時回傳 false
    /// Paste text and submit it, for the editor's own input line. Returns false when it cannot paste.
    bool submitText(const QString& text);
    /// 貼上這些檔案的路徑，照殼層的規則加引號 / Paste the paths of these files, quoted by the rules of the shell.
    bool offerFiles(const QStringList& paths);
    QString title() const;
    /// 這個終端機的代號；裡面的程式從環境變數讀得到 / This terminal's name, which programs inside find in their environment.
    QString name() const { return name_; }
    QString workingDirectory() const { return workingDirectory_; }

    void copySelection();
    void paste();

signals:
    void titleChanged(const QString& title);
    /// 程式響鈴或送出桌面通知 / The program rang the bell or sent a desktop notification.
    void attentionWanted(const QString& text);
    /// 使用者按了 Enter / The user pressed Enter.
    void submitted();
    void finished(int exitCode);
    void locationActivated(const QString& path, int line, int column);

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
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

    void onScreenChanged(const std::shared_ptr<const VtScreen>& screen, DirtyRegion dirty);
    void onFinished(int exitCode);
    void appendMessage(const QString& text);
    void repaintDirty(DirtyRegion dirty);
    void updateScrollBar(bool stickToBottom);
    bool atBottom() const;
    void scrollToBottom();
    bool sendInput(const QByteArray& bytes);
    void warnAboutInput();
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
    void paintPreedit(QPainter& painter) const;
    void updateCursorRow();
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
    /// 這次點擊或滾輪要不要交給程式 / Whether this click or wheel goes to the program.
    bool programGetsMouse(Qt::KeyboardModifiers modifiers) const;
    /// 把滑鼠事件回報給程式；不歸程式時回傳 false，由本地處理。
    /// Report a mouse event to the program; false when it is not the program's, so it is handled locally.
    bool reportMouse(MouseAction action, int button, QPointF position, Qt::KeyboardModifiers modifiers, bool force);
    bool pressMouse(const QMouseEvent* event);
    void updateMouseMode();

    std::shared_ptr<const VtScreen> screen_;
    PtyProcess* pty_;
    QPointer<QLabel> inputWarning_;
    std::array<QFont, 4> fonts_;
    std::array<QColor, 16> palette_;
    int cellWidth_ = 1;
    int cellHeight_ = 1;
    int ascent_ = 0;
    int lastCursorRow_ = 0;

    struct PendingLaunch {
        std::optional<QStringList> command;
        QProcessEnvironment environment;
        QByteArray input;
    };
    std::optional<PendingLaunch> pending_;
    QString workingDirectory_;
    /// 執行的程式；空的是預設的殼層 / The program it runs, or nothing for the default shell.
    QString program_;
    QString fallbackTitle_;
    QString name_;
    /// 輸入法還在組字的文字：只畫在游標處，確定後才送給程式。
    /// Text an input method is still composing: drawn at the cursor, sent to the program only once committed.
    QString preedit_;

    TextPoint selectionAnchor_;
    TextPoint selectionCaret_;
    bool selecting_ = false;

    // 滑鼠回報：按下時交給程式的按鈕，放開與拖曳也要交給它 / Buttons whose press went to the program,
    // so their drag and release go there too.
    MouseTracking mouseTracking_ = MouseTracking::Off;
    Qt::MouseButtons programButtons_;
    QPoint lastMouseCell_{-1, -1};
    int wheelRemainder_ = 0;
};

}  // namespace je
