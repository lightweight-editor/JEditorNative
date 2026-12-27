#include "ui/TerminalWidget.h"

#include "core/AgentSessions.h"
#include "core/PtyProcess.h"
#include "core/TerminalKeys.h"
#include "ui/DroppedFiles.h"
#include "ui/Theme.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDir>
#include <QDropEvent>
#include <QFileInfo>
#include <QFontMetrics>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cstdlib>

namespace je {

namespace {

constexpr int kInputWarningMs = 3500;
constexpr int kSubmitDelayMs = 150;
constexpr int kInitialColumns = 80;
constexpr int kInitialRows = 24;
constexpr char32_t kRunLimit = 0x250;  // 拉丁字母以內的字元等寬，可以整段畫 / Latin text is monospaced and drawn as runs.
constexpr int kCubeStart = 16;
constexpr int kGrayStart = 232;
constexpr int kCubeSize = 6;
constexpr int kCubeFirstLevel = 55;
constexpr int kCubeLevelStep = 40;
constexpr int kGrayBase = 8;
constexpr int kGrayStep = 10;
constexpr int kBasicColors = 8;
constexpr int kFontBold = 1;
constexpr int kFontItalic = 2;
// 程式結束時關掉它開的滑鼠與焦點回報，之後的點擊回到本地選取
// When the program ends, turn off the mouse and focus reporting it asked for, so clicks select locally again.
constexpr auto kResetMouseModes = "\x1b[?9;1000;1002;1003;1004;1006;1015l\x1b[?1007h";

// 與深色主題相配的 16 色（JetBrains 終端機的配色）/ 16 colours matching the dark theme (JetBrains' terminal palette).
constexpr std::array<QRgb, 16> kAnsiPalette = {
    0xff000000, 0xfff0524f, 0xff5c962c, 0xffa68a0d, 0xff3993d4, 0xffa771bf, 0xff00a3a3, 0xff808080,
    0xff595959, 0xffff4050, 0xff4fc414, 0xffe5bf00, 0xff1fb0ff, 0xffed7eed, 0xff00e5e5, 0xffffffff,
};
// 淺色配色用的 16 色：白色與亮色調深，在白底上才看得見
// The 16 colours for light schemes: white and the bright colours are darkened to stay visible on white.
constexpr std::array<QRgb, 16> kAnsiPaletteLight = {
    0xff000000, 0xffc4313a, 0xff3b7d1c, 0xff8a6c00, 0xff1f6fb5, 0xff8a4ba3, 0xff007a7a, 0xff6c707e,
    0xff494b57, 0xffe0303f, 0xff2f8f0f, 0xff9c7c00, 0xff1a5fd6, 0xffb03ab0, 0xff00898a, 0xff27282e,
};

int cubeLevel(int value) {
    return value == 0 ? 0 : kCubeFirstLevel + value * kCubeLevelStep;
}

QString cellString(char32_t ch) {
    return QString::fromUcs4(&ch, 1);
}

}  // namespace

TerminalWidget::TerminalWidget(QWidget* parent)
    : QAbstractScrollArea(parent),
      screen_(std::make_shared<VtScreen>(kInitialColumns, kInitialRows)),
      pty_(new PtyProcess(this)) {
    static int count = 0;
    name_ = agentTerminalName(++count);
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // 每次都畫滿整個區域，不必先清背景 / Every paint covers its whole area, so no background erase first.
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    viewport()->setCursor(Qt::IBeamCursor);
    viewport()->setAcceptDrops(true);
    applyFont();
    applyPalette();
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, this, &TerminalWidget::applyFont);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &TerminalWidget::applyPalette);
    connect(pty_, &PtyProcess::screenChanged, this, &TerminalWidget::onScreenChanged);
    connect(pty_, &PtyProcess::startFailed, this, [this](const QString& error) {
        appendMessage(QStringLiteral("\x1b[31m%1\x1b[0m\r\n").arg(error));
    });
    connect(pty_, &PtyProcess::finished, this, &TerminalWidget::onFinished);
}

TerminalWidget::~TerminalWidget() = default;

void TerminalWidget::start(const std::optional<QStringList>& command, const QString& workingDirectory,
                           const QProcessEnvironment& environment) {
    if (isRunning()) {
        return;
    }
    pending_ = PendingLaunch{command, environment, {}};
    pending_->environment.insert(QLatin1StringView(kAgentTerminalVariable), name_);
#ifdef Q_OS_WIN
    // 在這個終端機裡進入 WSL 時也帶過去，裡面的代理才認得出是哪個終端機的 / Goes along into WSL as well, so that an agent in there is known to belong to
    // this terminal.
    const QString shared = QLatin1StringView(kAgentTerminalVariable) + QStringLiteral("/u");
    const QString others = pending_->environment.value(QStringLiteral("WSLENV"));
    pending_->environment.insert(QStringLiteral("WSLENV"), others.isEmpty() ? shared : others + u':' + shared);
#endif
    workingDirectory_ = workingDirectory;
    program_ = command ? command->value(0) : QString();
    fallbackTitle_ = command ? QFileInfo(command->value(0)).completeBaseName() : tr("Local");
    QTimer::singleShot(0, this, &TerminalWidget::startPending);
}

void TerminalWidget::startPending() {
    if (!pending_ || !isVisible()) {
        return;
    }
    const auto launch = std::move(*pending_);
    pending_.reset();
    updateGridSize();
    QString error;
    if (!pty_->start(launch.command, workingDirectory_, launch.environment, screen_->columns(), screen_->rows(), &error)) {
        appendMessage(QStringLiteral("\x1b[31m%1\x1b[0m\r\n").arg(error));
        emit finished(-1);
        return;
    }
    sendInput(launch.input);
}

void TerminalWidget::sendText(const QString& text) {
    if (text.size() > PtyProcess::kInputLimit) {
        warnAboutInput();
        return;
    }
    sendInput(text.toUtf8());
}

bool TerminalWidget::offerText(const QString& text) {
    if (!isRunning() || !screen_->bracketedPaste() || text.size() > PtyProcess::kInputLimit) {
        return false;
    }
    scrollToBottom();
    return sendInput(terminalPasteBytes(text, true));
}

bool TerminalWidget::submitText(const QString& text) {
    if (!offerText(text)) {
        return false;
    }
    // 緊接著貼上的 Enter 會被有些代理當成貼上內容的換行 / Some agents take an Enter right behind a paste as one more pasted line break.
    QTimer::singleShot(kSubmitDelayMs, this, [this] {
        sendInput(QByteArrayLiteral("\r"));
        emit submitted();
    });
    return true;
}

qint64 TerminalWidget::processId() const {
    return pty_->processId();
}

bool TerminalWidget::isRunning() const {
    return pending_.has_value() || pty_->isRunning();
}

QString TerminalWidget::title() const {
    return screen_->title().isEmpty() ? fallbackTitle_ : screen_->title();
}

void TerminalWidget::onScreenChanged(const std::shared_ptr<const VtScreen>& screen, DirtyRegion dirty) {
    const bool changed = screen_->title() != screen->title();
    const bool attention = screen->attentionCount() > screen_->attentionCount();
    // 重新排行後行號都變了，選取範圍已經指不到原本的文字
    // After a reflow every line number moved, so the selection no longer points at its text.
    if (screen->layoutGeneration() != screen_->layoutGeneration()) {
        selectionAnchor_ = selectionCaret_;
        selecting_ = false;
    }
    screen_ = screen;
    updateMouseMode();
    repaintDirty(dirty);
    if (changed) {
        emit titleChanged(title());
    }
    if (attention) {
        emit attentionWanted(screen_->attentionText());
    }
}

void TerminalWidget::onFinished(int exitCode) {
    // 結束後游標藏起來，免得看起來還能輸入 / Hide the cursor afterwards so it does not look like it takes input.
    appendMessage(tr("\r\n[Process finished with exit code %1]\r\n").arg(exitCode) + QStringLiteral("\x1b[?25l")
                  + QString::fromLatin1(kResetMouseModes));
    emit finished(exitCode);
}

void TerminalWidget::appendMessage(const QString& text) {
    auto screen = std::make_shared<VtScreen>(*screen_);
    screen->feed(text);
    onScreenChanged(screen, screen->takeDirty());
}

void TerminalWidget::repaintDirty(DirtyRegion dirty) {
    const bool bottom = atBottom();
    const int historyBefore = verticalScrollBar()->maximum();
    updateScrollBar(bottom);
    const bool historyChanged = verticalScrollBar()->maximum() != historyBefore;
    if (dirty.full || historyChanged || !bottom) {
        if (!dirty.isEmpty() || historyChanged) {
            viewport()->update();
        }
    } else {
        // 只重畫變動的列與游標前後所在的列 / Only the changed rows and the cursor's old and new rows.
        int first = std::min(lastCursorRow_, screen_->cursorRow());
        int last = std::max(lastCursorRow_, screen_->cursorRow());
        if (!dirty.isEmpty()) {
            first = std::min(first, dirty.first);
            last = std::max(last, dirty.last);
        }
        viewport()->update(0, first * cellHeight_, viewport()->width(), (last - first + 1) * cellHeight_);
    }
    lastCursorRow_ = screen_->cursorRow();
}

void TerminalWidget::updateScrollBar(bool stickToBottom) {
    QScrollBar* bar = verticalScrollBar();
    bar->setPageStep(screen_->rows());
    bar->setRange(0, screen_->historySize());
    if (stickToBottom) {
        bar->setValue(bar->maximum());
    }
}

bool TerminalWidget::atBottom() const {
    return verticalScrollBar()->value() >= verticalScrollBar()->maximum();
}

void TerminalWidget::scrollToBottom() {
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

void TerminalWidget::scrollContentsBy(int, int) {
    viewport()->update();
}

void TerminalWidget::applyFont() {
    const QFont base = editorFont();
    for (int index = 0; index < static_cast<int>(fonts_.size()); ++index) {
        QFont font = base;
        font.setBold((index & kFontBold) != 0);
        font.setItalic((index & kFontItalic) != 0);
        fonts_[static_cast<std::size_t>(index)] = font;
    }
    const QFontMetrics metrics(base);
    cellWidth_ = std::max(1, metrics.horizontalAdvance(u'M'));
    cellHeight_ = std::max(1, metrics.height());
    ascent_ = metrics.ascent();
    if (isVisible()) {
        updateGridSize();
    }
    viewport()->update();
}

void TerminalWidget::applyPalette() {
    const std::array<QRgb, 16>& colours = currentTheme().editorDark ? kAnsiPalette : kAnsiPaletteLight;
    for (std::size_t index = 0; index < palette_.size(); ++index) {
        palette_[index] = QColor::fromRgb(colours[index]);
    }
    viewport()->update();
}

void TerminalWidget::updateGridSize() {
    const int columns = std::max(1, viewport()->width() / cellWidth_);
    const int rows = std::max(1, viewport()->height() / cellHeight_);
    if (pty_->isRunning()) {
        pty_->resize(columns, rows);
    } else if (columns != screen_->columns() || rows != screen_->rows()) {
        auto screen = std::make_shared<VtScreen>(*screen_);
        screen->resize(columns, rows);
        onScreenChanged(screen, screen->takeDirty());
    }
}

void TerminalWidget::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    updateGridSize();
}

void TerminalWidget::showEvent(QShowEvent* event) {
    QAbstractScrollArea::showEvent(event);
    startPending();
}

bool TerminalWidget::sendInput(const QByteArray& bytes) {
    // Python Console 可能在第一次排版前就收到要執行的選取內容。
    // The Python console can receive a selection to execute before its first layout.
    if (bytes.isEmpty() || !isRunning()) {
        return false;
    }
    if (pending_) {
        if (bytes.size() <= PtyProcess::kInputLimit - pending_->input.size()) {
            pending_->input += bytes;
            return true;
        }
    } else if (pty_->write(bytes)) {
        return true;
    }
    warnAboutInput();
    return false;
}

void TerminalWidget::warnAboutInput() {
    if (!inputWarning_) {
        inputWarning_ = new QLabel(tr("Terminal input is full. Try a smaller selection."), viewport());
        inputWarning_->setAutoFillBackground(true);
        inputWarning_->adjustSize();
        inputWarning_->show();
        QTimer::singleShot(kInputWarningMs, inputWarning_, &QObject::deleteLater);
    }
}

// ---- 鍵盤 / Keyboard ----

bool TerminalWidget::keepsIdeShortcut(const QKeyEvent* event) const {
    // 這些快捷鍵留給 IDE，其他全部送進終端機（PyCharm 的「覆寫 IDE 快捷鍵」）
    // These stay with the IDE; everything else goes to the terminal, as PyCharm's "override IDE shortcuts".
    static const QList<QKeyCombination> kept = {
        QKeyCombination(Qt::ALT, Qt::Key_F12),           QKeyCombination(Qt::CTRL | Qt::SHIFT, Qt::Key_A),
        QKeyCombination(Qt::SHIFT, Qt::Key_Escape),      QKeyCombination(Qt::CTRL, Qt::Key_Tab),
        QKeyCombination(Qt::CTRL | Qt::SHIFT, Qt::Key_T), QKeyCombination(Qt::SHIFT, Qt::Key_F10),
        QKeyCombination(Qt::CTRL | Qt::SHIFT, Qt::Key_F10),
        QKeyCombination(Qt::CTRL, Qt::Key_F2),           QKeyCombination(Qt::SHIFT, Qt::Key_F9),
        QKeyCombination(Qt::CTRL | Qt::SHIFT, Qt::Key_F12), QKeyCombination(Qt::CTRL | Qt::ALT | Qt::SHIFT, Qt::Key_A),
    };
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const QKeyCombination combination(modifiers, static_cast<Qt::Key>(event->key()));
    const bool toolWindow = modifiers == Qt::AltModifier && event->key() >= Qt::Key_1 && event->key() <= Qt::Key_9;
    return toolWindow || kept.contains(combination);
}

bool TerminalWidget::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (!keepsIdeShortcut(key)) {
            event->accept();
            return true;
        }
    }
    return QAbstractScrollArea::event(event);
}

bool TerminalWidget::focusNextPrevChild(bool) {
    return false;  // Tab 是給殼層補全用的 / Tab belongs to the shell's completion.
}

bool TerminalWidget::handleClipboardKey(const QKeyEvent* event) {
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    const int key = event->key();
    const bool control = modifiers == Qt::ControlModifier;
    const bool controlShift = modifiers == (Qt::ControlModifier | Qt::ShiftModifier);
    // Ctrl+C 有選取時複製，沒有時送中斷給程式 / Ctrl+C copies a selection, otherwise interrupts the program.
    if (key == Qt::Key_C && ((control && hasSelection()) || controlShift)) {
        copySelection();
        clearSelection();
        return true;
    }
    if ((key == Qt::Key_V && (control || controlShift)) || (key == Qt::Key_Insert && modifiers == Qt::ShiftModifier)) {
        paste();
        return true;
    }
    if (modifiers == Qt::ShiftModifier && (key == Qt::Key_PageUp || key == Qt::Key_PageDown)) {
        verticalScrollBar()->triggerAction(key == Qt::Key_PageUp ? QAbstractSlider::SliderPageStepSub
                                                                 : QAbstractSlider::SliderPageStepAdd);
        return true;
    }
    return false;
}

void TerminalWidget::keyPressEvent(QKeyEvent* event) {
    if (handleClipboardKey(event)) {
        return;
    }
    const QByteArray bytes =
        terminalKeyBytes(event->key(), event->modifiers(), event->text(), screen_->applicationCursorKeys());
    if (bytes.isEmpty()) {
        event->ignore();
        return;
    }
    clearSelection();
    scrollToBottom();
    sendInput(bytes);
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        emit submitted();
    }
}

void TerminalWidget::inputMethodEvent(QInputMethodEvent* event) {
    // 輸入法選好的字直接送出（中文輸入）/ Text committed by an input method is sent as typed (Chinese input).
    if (!event->commitString().isEmpty()) {
        scrollToBottom();
        sendInput(event->commitString().toUtf8());
    }
    // 組字中的文字不送給程式，但要畫出來，否則打注音、拼音時看不到正在拼的字
    // Composing text is not sent to the program, but it must be drawn, or Zhuyin and Pinyin input is typed blind.
    if (preedit_ != event->preeditString()) {
        preedit_ = event->preeditString();
        if (!preedit_.isEmpty()) {
            scrollToBottom();
        }
        updateCursorRow();
    }
    event->accept();
}

QVariant TerminalWidget::inputMethodQuery(Qt::InputMethodQuery query) const {
    if (query == Qt::ImEnabled) {
        return true;
    }
    if (query == Qt::ImCursorRectangle) {
        // 往回捲時游標列在畫面下方，候選字窗要跟著它 / Scrolled back, the cursor row sits lower; the candidate window follows it.
        const int scrolledBack = verticalScrollBar()->maximum() - verticalScrollBar()->value();
        return cursorRect().translated(viewport()->pos() + QPoint(0, scrolledBack * cellHeight_));
    }
    return QAbstractScrollArea::inputMethodQuery(query);
}

void TerminalWidget::updateCursorRow() {
    viewport()->update(0, cursorRect().top(), viewport()->width(), cellHeight_);
}

void TerminalWidget::copySelection() {
    if (!hasSelection()) {
        return;
    }
    const TextPoint start = std::min(selectionAnchor_, selectionCaret_);
    const TextPoint end = std::max(selectionAnchor_, selectionCaret_);
    const qint64 dropped = screen_->droppedLines();
    const int fromLine = static_cast<int>(std::max<qint64>(0, start.line - dropped));
    const int toLine = static_cast<int>(std::max<qint64>(0, end.line - dropped));
    QApplication::clipboard()->setText(screen_->text(fromLine, start.column, toLine, end.column));
}

bool TerminalWidget::offerFiles(const QStringList& paths) {
    if (!isRunning()) {
        return false;
    }
    bool offered = false;
    for (const QString& path : paths) {
        const QString text = droppedPathText(path, program_);
        if (text.isEmpty() || text.size() > PtyProcess::kInputLimit) {
            continue;
        }
        // 一個檔案貼一次：代理只有在貼上的整段就是路徑時，才會把圖片附上
        // One paste for each file: agents attach a picture only when the whole paste is its path.
        sendInput(terminalPasteBytes(text, screen_->bracketedPaste()) + ' ');
        offered = true;
    }
    if (offered) {
        scrollToBottom();
    }
    return offered;
}

void TerminalWidget::dragEnterEvent(QDragEnterEvent* event) {
    dragMoveEvent(event);
}

void TerminalWidget::dragMoveEvent(QDragMoveEvent* event) {
    if (!isRunning() || localFiles(event->mimeData()).isEmpty()) {
        event->ignore();
        return;
    }
    // 只取路徑，檔案留在原處 / Only the path is taken; the file stays where it is.
    event->setDropAction(Qt::CopyAction);
    event->accept();
}

void TerminalWidget::dropEvent(QDropEvent* event) {
    if (!offerFiles(localFiles(event->mimeData()))) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::CopyAction);
    event->accept();
    window()->activateWindow();
    setFocus();
}

void TerminalWidget::paste() {
    const QMimeData* clipboard = QApplication::clipboard()->mimeData();
    // 從檔案總管複製的檔案沒有文字，Qt 會給 file:// 網址 / Files copied in Explorer carry no text, and Qt would give file:// addresses.
    if (clipboard != nullptr && !clipboard->hasFormat(QStringLiteral("text/plain")) && offerFiles(localFiles(clipboard))) {
        return;
    }
    const QString text = QApplication::clipboard()->text();
    if (text.size() > PtyProcess::kInputLimit) {
        warnAboutInput();
        return;
    }
    if (!text.isEmpty()) {
        scrollToBottom();
        sendInput(terminalPasteBytes(text, screen_->bracketedPaste()));
    }
}

// ---- 滑鼠與選取 / Mouse and selection ----

TerminalWidget::TextPoint TerminalWidget::pointAt(const QPoint& position, bool roundToNearest) const {
    const int line = std::clamp(verticalScrollBar()->value() + position.y() / cellHeight_, 0, screen_->lineCount() - 1);
    const int offset = roundToNearest ? cellWidth_ / 2 : 0;
    const int column = std::clamp((position.x() + offset) / cellWidth_, 0, screen_->columns());
    return {screen_->droppedLines() + line, column};
}

bool TerminalWidget::isSelected(qint64 absoluteLine, int column) const {
    if (!hasSelection()) {
        return false;
    }
    const TextPoint point{absoluteLine, column};
    return point >= std::min(selectionAnchor_, selectionCaret_) && point < std::max(selectionAnchor_, selectionCaret_);
}

void TerminalWidget::clearSelection() {
    if (hasSelection()) {
        selectionAnchor_ = selectionCaret_;
        viewport()->update();
    }
}

bool TerminalWidget::programGetsMouse(Qt::KeyboardModifiers modifiers) const {
    // 往回捲著看歷史時滑鼠留在本地：畫面上的格子不是程式的畫面
    // Scrolled back into the history the mouse stays local: the cells shown are not the program's screen.
    return pty_->isRunning() && atBottom() && mouseGoesToProgram(screen_->mouseTracking(), modifiers);
}

bool TerminalWidget::reportMouse(MouseAction action, int button, QPointF position, Qt::KeyboardModifiers modifiers,
                                 bool force) {
    if (!pty_->isRunning() || (!force && !programGetsMouse(modifiers))) {
        return false;
    }
    const QPoint cell(std::clamp(static_cast<int>(position.x()) / cellWidth_, 0, screen_->columns() - 1),
                      std::clamp(static_cast<int>(position.y()) / cellHeight_, 0, screen_->rows() - 1));
    // 同一格裡的移動不重複回報 / Motion within one cell is reported once.
    if (action == MouseAction::Motion && cell == lastMouseCell_) {
        return true;
    }
    lastMouseCell_ = cell;
    const TerminalMouseEvent report{action, button, cell.x(), cell.y(), modifiers};
    sendInput(encodeMouseEvent(report, screen_->mouseTracking(), screen_->mouseEncoding()));
    return true;
}

bool TerminalWidget::pressMouse(const QMouseEvent* event) {
    const int button = mouseButtonCode(event->button());
    if (button < 0 || !reportMouse(MouseAction::Press, button, event->position(), event->modifiers(), false)) {
        return false;
    }
    programButtons_ |= event->button();
    return true;
}

void TerminalWidget::updateMouseMode() {
    const MouseTracking tracking = screen_->mouseTracking();
    if (tracking == mouseTracking_) {
        return;
    }
    mouseTracking_ = tracking;
    programButtons_ = {};
    lastMouseCell_ = QPoint(-1, -1);
    // 1003 要連沒按按鈕的移動都收到；程式要滑鼠時游標改成箭頭，提示點擊不再是選取
    // 1003 needs motion without buttons too; with the program owning the mouse the pointer becomes an
    // arrow, a hint that clicking no longer selects.
    viewport()->setMouseTracking(tracking == MouseTracking::AnyMotion);
    viewport()->setCursor(tracking == MouseTracking::Off ? Qt::IBeamCursor : Qt::ArrowCursor);
}

void TerminalWidget::mousePressEvent(QMouseEvent* event) {
    setFocus(Qt::MouseFocusReason);
    if (pressMouse(event) || event->button() != Qt::LeftButton) {
        return;
    }
    const TextPoint point = pointAt(event->position().toPoint(), true);
    // Shift 加點擊平常是延伸選取；程式要了滑鼠時 Shift 是改回本地選取，從這裡開始選
    // Shift+click normally extends the selection; when the program owns the mouse Shift means local
    // selection, which starts here.
    const bool extend =
        (event->modifiers() & Qt::ShiftModifier) != 0 && screen_->mouseTracking() == MouseTracking::Off;
    if (!extend) {
        selectionAnchor_ = point;
    }
    selectionCaret_ = point;
    selecting_ = true;
    viewport()->update();
}

void TerminalWidget::mouseMoveEvent(QMouseEvent* event) {
    const bool force = (event->buttons() & programButtons_) != 0;
    // 本地選取的拖曳不交給程式 / A local selection drag stays local.
    const bool localDrag = selecting_ && (event->buttons() & Qt::LeftButton) != 0 && !force;
    if (!localDrag && reportMouse(MouseAction::Motion, heldMouseButton(event->buttons()), event->position(),
                                  event->modifiers(), force)) {
        return;
    }
    if (selecting_ && (event->buttons() & Qt::LeftButton) != 0) {
        selectionCaret_ = pointAt(event->position().toPoint(), true);
        viewport()->update();
    }
}

void TerminalWidget::mouseReleaseEvent(QMouseEvent* event) {
    // 只有按下時交給程式的按鈕，放開才回報 / Only a button whose press went to the program reports its release.
    const bool program = (programButtons_ & event->button()) != 0;
    programButtons_ &= ~Qt::MouseButtons(event->button());
    const int button = mouseButtonCode(event->button());
    if (!program || button < 0
        || !reportMouse(MouseAction::Release, button, event->position(), event->modifiers(), true)) {
        QAbstractScrollArea::mouseReleaseEvent(event);
    }
}

void TerminalWidget::wheelEvent(QWheelEvent* event) {
    const int delta = event->angleDelta().y();
    const bool program = programGetsMouse(event->modifiers());
    // 替代畫面（less、vim）沒有滑鼠模式時，滾輪換成方向鍵 / In the alternate screen (less, vim) without
    // mouse mode, the wheel becomes arrow keys.
    const bool arrows = !program && pty_->isRunning() && atBottom() && screen_->alternateScreen()
                        && screen_->alternateScroll() && screen_->mouseTracking() == MouseTracking::Off;
    if (delta == 0 || (!program && !arrows)) {
        wheelRemainder_ = 0;
        QAbstractScrollArea::wheelEvent(event);
        return;
    }
    event->accept();
    const int steps = takeWheelSteps(wheelRemainder_, delta);
    if (arrows) {
        sendInput(alternateScrollBytes(steps * QApplication::wheelScrollLines(), screen_->applicationCursorKeys()));
        return;
    }
    const int button = steps > 0 ? kMouseWheelUp : kMouseWheelDown;
    for (int step = 0; step < std::abs(steps); ++step) {
        reportMouse(MouseAction::Press, button, event->position(), event->modifiers(), false);
    }
}

void TerminalWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    // 程式要滑鼠時，雙擊就是再按一次 / With the program owning the mouse, a double click is another press.
    if (pressMouse(event) || event->button() != Qt::LeftButton) {
        return;
    }
    selecting_ = false;
    const TextPoint point = pointAt(event->position().toPoint(), false);
    if (!activateLocation(point)) {
        selectWordAt(point);
    }
}

void TerminalWidget::selectWordAt(const TextPoint& point) {
    const int index = static_cast<int>(point.line - screen_->droppedLines());
    const auto& cells = screen_->line(index).cells;
    const auto isWordCell = [&cells](int column) {
        return column >= 0 && column < static_cast<int>(cells.size())
               && cells[static_cast<std::size_t>(column)].ch != U' ';
    };
    if (!isWordCell(point.column)) {
        return;
    }
    int start = point.column;
    int end = point.column;
    while (isWordCell(start - 1)) {
        --start;
    }
    while (isWordCell(end + 1)) {
        ++end;
    }
    selectionAnchor_ = {point.line, start};
    selectionCaret_ = {point.line, end + 1};
    viewport()->update();
}

bool TerminalWidget::activateLocation(const TextPoint& point) {
    const QString line = screen_->lineText(static_cast<int>(point.line - screen_->droppedLines()));
    // Python 追蹤訊息的 File "path", line N，或常見的 path:line[:col]
    // A Python traceback's File "path", line N, or the common path:line[:col].
    static const QRegularExpression traceback(QStringLiteral(R"re(File "([^"]+)", line (\d+))re"));
    static const QRegularExpression compact(
        QStringLiteral(R"re(([A-Za-z]:[\\/][^:\s]+|[^:\s]+\.\w+):(\d+)(?::(\d+))?)re"));
    QRegularExpressionMatch match = traceback.match(line);
    if (!match.hasMatch()) {
        match = compact.match(line);
    }
    if (!match.hasMatch()) {
        return false;
    }
    QString path = match.captured(1);
    if (QDir::isRelativePath(path)) {
        path = QDir(workingDirectory_).filePath(path);
    }
    if (!QFileInfo(path).isFile()) {
        return false;
    }
    const int column = match.lastCapturedIndex() >= 3 ? std::max(0, match.captured(3).toInt() - 1) : 0;
    emit locationActivated(QDir::cleanPath(path), match.captured(2).toInt() - 1, column);
    return true;
}

void TerminalWidget::contextMenuEvent(QContextMenuEvent* event) {
    // 右鍵已經回報給程式（例如 htop、vim 的選單）就不再跳出本地選單
    // A right click reported to the program (htop's or vim's menus, say) opens no local menu.
    if (event->reason() == QContextMenuEvent::Mouse && programGetsMouse(event->modifiers())) {
        return;
    }
    QMenu menu(this);
    QAction* copy = menu.addAction(tr("Copy"), this, &TerminalWidget::copySelection);
    copy->setEnabled(hasSelection());
    menu.addAction(tr("Paste"), this, &TerminalWidget::paste);
    menu.exec(event->globalPos());
}

void TerminalWidget::focusInEvent(QFocusEvent* event) {
    QAbstractScrollArea::focusInEvent(event);
    if (screen_->focusReporting()) {
        sendInput(focusReportBytes(true));
    }
    viewport()->update(cursorRect());
}

void TerminalWidget::focusOutEvent(QFocusEvent* event) {
    QAbstractScrollArea::focusOutEvent(event);
    selecting_ = false;
    if (screen_->focusReporting()) {
        sendInput(focusReportBytes(false));
    }
    // 離開時輸入法會放棄組字，不留下畫著的殘字 / Leaving abandons the composition; do not keep drawing it.
    if (!preedit_.isEmpty()) {
        preedit_.clear();
        updateCursorRow();
    }
    viewport()->update(cursorRect());
}

// ---- 繪製 / Painting ----

QColor TerminalWidget::color(TermColor value, bool foreground, bool bold) const {
    const Theme& theme = currentTheme();
    switch (value.kind()) {
    case TermColor::Kind::Default:
        return foreground ? theme.editorForeground : theme.consoleBackground;
    case TermColor::Kind::Rgb:
        return QColor::fromRgb(value.rgb());
    case TermColor::Kind::Indexed:
        break;
    }
    const int index = value.index();
    if (index < kCubeStart) {
        // 粗體的基本色顯示成亮色，與多數終端機相同 / Bold basic colours show bright, as in most terminals.
        const bool brighten = bold && foreground && index < kBasicColors;
        return palette_[static_cast<std::size_t>(brighten ? index + kBasicColors : index)];
    }
    if (index < kGrayStart) {
        const int cube = index - kCubeStart;
        return QColor(cubeLevel(cube / (kCubeSize * kCubeSize)), cubeLevel(cube / kCubeSize % kCubeSize),
                      cubeLevel(cube % kCubeSize));
    }
    const int gray = kGrayBase + (index - kGrayStart) * kGrayStep;
    return QColor(gray, gray, gray);
}

TerminalWidget::CellColors TerminalWidget::colorsFor(const TermCell& cell, bool selected) const {
    const bool bold = (cell.flags & kCellBold) != 0;
    CellColors colors{color(cell.fg, true, bold), color(cell.bg, false, false)};
    if ((cell.flags & kCellInverse) != 0) {
        std::swap(colors.foreground, colors.background);
    }
    if (selected) {
        colors.background = currentTheme().selection;
    }
    return colors;
}

const QFont& TerminalWidget::fontFor(quint8 flags) const {
    const int index = ((flags & kCellBold) != 0 ? kFontBold : 0) | ((flags & kCellItalic) != 0 ? kFontItalic : 0);
    return fonts_[static_cast<std::size_t>(index)];
}

void TerminalWidget::paintEvent(QPaintEvent* event) {
    QPainter painter(viewport());
    const QRect area = event->rect();
    painter.fillRect(area, currentTheme().consoleBackground);
    const int top = verticalScrollBar()->value();
    const int firstRow = area.top() / cellHeight_;
    const int lastRow = area.bottom() / cellHeight_;
    for (int row = firstRow; row <= lastRow && top + row < screen_->lineCount(); ++row) {
        paintLine(painter, top + row, row * cellHeight_);
    }
    if (atBottom()) {
        paintCursor(painter);
        if (!preedit_.isEmpty()) {
            paintPreedit(painter);
        }
    }
}

void TerminalWidget::paintLine(QPainter& painter, int lineIndex, int y) const {
    const TermLine& line = screen_->line(lineIndex);
    const qint64 absoluteLine = screen_->droppedLines() + lineIndex;
    paintBackgrounds(painter, line, absoluteLine, y);
    paintText(painter, line, absoluteLine, y);
}

void TerminalWidget::paintBackgrounds(QPainter& painter, const TermLine& line, qint64 absoluteLine, int y) const {
    const QColor background = currentTheme().consoleBackground;
    const int count = static_cast<int>(line.cells.size());
    int runStart = 0;
    QColor runColor = background;
    // 相鄰同色的格子合成一個矩形 / Neighbouring cells of one colour are filled as one rectangle.
    for (int column = 0; column <= count; ++column) {
        const QColor current =
            column < count
                ? colorsFor(line.cells[static_cast<std::size_t>(column)], isSelected(absoluteLine, column)).background
                : background;
        if (current != runColor) {
            if (runColor != background) {
                painter.fillRect(runStart * cellWidth_, y, (column - runStart) * cellWidth_, cellHeight_, runColor);
            }
            runStart = column;
            runColor = current;
        }
    }
}

void TerminalWidget::paintText(QPainter& painter, const TermLine& line, qint64 absoluteLine, int y) const {
    QString run;
    int runStart = 0;
    quint8 runFlags = 0;
    QColor runColor;
    const auto flush = [&] {
        if (!run.isEmpty()) {
            painter.setFont(fontFor(runFlags));
            painter.setPen(runColor);
            painter.drawText(runStart * cellWidth_, y + ascent_, run);
            if ((runFlags & kCellUnderline) != 0) {
                const int baseline = y + ascent_ + 1;
                const int end = (runStart + static_cast<int>(run.size())) * cellWidth_;
                painter.drawLine(runStart * cellWidth_, baseline, end, baseline);
            }
            run.clear();
        }
    };
    for (int column = 0; column < static_cast<int>(line.cells.size()); ++column) {
        const TermCell& cell = line.cells[static_cast<std::size_t>(column)];
        if ((cell.flags & kCellWideTail) != 0) {
            continue;
        }
        const QColor foreground = colorsFor(cell, isSelected(absoluteLine, column)).foreground;
        const quint8 style = cell.flags & (kCellBold | kCellItalic | kCellUnderline);
        const bool runnable = cell.ch < kRunLimit && (cell.flags & kCellWide) == 0;
        if (!runnable || style != runFlags || foreground != runColor || run.isEmpty()) {
            flush();
            runStart = column;
            runFlags = style;
            runColor = foreground;
        }
        // 寬字元與其他文字逐字畫在自己的格子上，備援字型寬度不同也不會擠歪
        // Wide and other characters are drawn one by one in their own cells, so fallback fonts of
        // another width cannot push the rest of the line out of place.
        run += cellString(cell.ch);
        if (!runnable) {
            flush();
        }
    }
    flush();
}

QRect TerminalWidget::cursorRect() const {
    const TermLine& line = screen_->screenLine(screen_->cursorRow());
    const auto column = static_cast<std::size_t>(screen_->cursorColumn());
    const bool wide = column < line.cells.size() && (line.cells[column].flags & kCellWide) != 0;
    return {screen_->cursorColumn() * cellWidth_, screen_->cursorRow() * cellHeight_, cellWidth_ * (wide ? 2 : 1),
            cellHeight_};
}

void TerminalWidget::paintCursor(QPainter& painter) const {
    if (!screen_->cursorVisible()) {
        return;
    }
    const QRect rect = cursorRect();
    const QColor cursorColor = currentTheme().editorForeground;
    if (!hasFocus()) {
        painter.setPen(cursorColor);
        painter.drawRect(rect.adjusted(0, 0, -1, -1));
        return;
    }
    painter.fillRect(rect, cursorColor);
    const TermLine& line = screen_->screenLine(screen_->cursorRow());
    const auto column = static_cast<std::size_t>(screen_->cursorColumn());
    if (column < line.cells.size() && line.cells[column].ch != U' ') {
        painter.setFont(fontFor(line.cells[column].flags));
        painter.setPen(currentTheme().consoleBackground);
        painter.drawText(rect.left(), rect.top() + ascent_, cellString(line.cells[column].ch));
    }
}

void TerminalWidget::paintPreedit(QPainter& painter) const {
    // 組字文字蓋在游標處並加底線，和一般輸入框的行內組字一樣
    // The composing text covers the cursor position with an underline, like inline composition in a text field.
    const QFont& font = fonts_[0];
    const QRect cursor = cursorRect();
    const QRect area(cursor.left(), cursor.top(), QFontMetrics(font).horizontalAdvance(preedit_), cellHeight_);
    const Theme& theme = currentTheme();
    painter.fillRect(area, theme.consoleBackground);
    painter.setFont(font);
    painter.setPen(theme.editorForeground);
    painter.drawText(area.left(), area.top() + ascent_, preedit_);
    const int underline = area.top() + ascent_ + 1;
    painter.drawLine(area.left(), underline, area.right(), underline);
}

}  // namespace je
