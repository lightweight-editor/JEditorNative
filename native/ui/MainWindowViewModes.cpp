// MainWindow 的 View › Appearance 模式：專注模式、簡報模式、禪模式與全螢幕，像 PyCharm。
// 一次只有一種；進入前記下版面、各個列與字型縮放，離開時照原樣還原。模式不存進設定：重新啟動一律是平常的版面。
// The main window's View › Appearance modes: Distraction Free, Presentation, Zen and Full Screen, as in
// PyCharm. One at a time; entering records the layout, the bars and the font zoom, and leaving puts them
// back exactly. Modes are never saved: a restart always opens the ordinary layout.

#include "ui/MainWindow.h"

#include "core/EditorViewOptions.h"
#include "ui/Breadcrumbs.h"
#include "ui/CodeEditor.h"
#include "ui/EditorDecorations.h"
#include "ui/EditorSplit.h"
#include "ui/NotificationCenter.h"
#include "ui/RunGutter.h"
#include "ui/Theme.h"
#include "ui/WelcomePage.h"

#include <QAction>
#include <QDockWidget>
#include <QEvent>
#include <QFontMetricsF>
#include <QLayout>
#include <QMenu>
#include <QPalette>
#include <QScrollBar>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTextDocument>
#include <QTimer>
#include <QToolBar>
#include <QtMath>

#include <algorithm>
#include <functional>
#include <utility>

namespace je {

namespace {

// 簡報模式的編輯器字型大小，與 PyCharm 的預設相同；原本就更大時保持原樣
// The Presentation Mode editor font size, PyCharm's default; a larger font stays as it is.
constexpr int kPresentationPointSize = 24;
// 置中的欄位在右邊界之外多留幾個字元，游標停在邊界上也不會貼著捲軸
// A few characters beyond the right margin, so a caret on the margin never touches the scroll bar.
constexpr int kColumnSlackCharacters = 2;
// 縮放一次一級；字型碰到上下限就停，這只是保險 / Zoom moves one step at a time and stops at the font limits;
// this is only a safety bound.
constexpr int kMaxZoomSteps = 128;
// 記在模式動作上的模式編號 / The mode number kept on each mode action.
constexpr char kViewModeProperty[] = "jeViewMode";

// 事件過濾器比 closeEvent 早執行：視窗存版面之前先離開模式
// Event filters run before closeEvent, so the mode is left before the window saves its layout.
class CloseNotifier : public QObject {
public:
    CloseNotifier(QObject* parent, std::function<void()> onClose) : QObject(parent), onClose_(std::move(onClose)) {}

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == parent() && event->type() == QEvent::Close) {
            onClose_();
        }
        return false;
    }

private:
    std::function<void()> onClose_;
};

// 收起一個目前看得到的列，並記下來好還原 / Hide a bar that shows now and remember it for the restore.
void hideAndRemember(QWidget* bar, const QWidget* window, QList<QPointer<QWidget>>& hidden) {
    if (bar != nullptr && bar->isVisibleTo(window)) {
        hidden.append(bar);
        bar->hide();
    }
}

// 右邊界寬的一欄文字加上行號區、捲軸與外框；.editorconfig 的 max_line_length 優先
// A column of right-margin width plus the gutter, scroll bar and frame; .editorconfig's max_line_length wins.
int editorColumnWidth(const CodeEditor* editor, int rightMargin, const QWidget* window) {
    if (rightMargin <= 0) {
        rightMargin = EditorViewOptions::kDefaultRightMargin;
    }
    if (editor == nullptr) {
        const QFontMetricsF metrics(editorFont());
        return qCeil((rightMargin + kColumnSlackCharacters) * metrics.horizontalAdvance(u' '))
            + window->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    }
    const QVariant configured = editor->property("jeRightMargin");
    const int columns = (configured.isValid() && configured.toInt() > 0 ? configured.toInt() : rightMargin) + kColumnSlackCharacters;
    const QFontMetricsF metrics(editor->font());
    const qreal text = columns * metrics.horizontalAdvance(u' ') + 2 * editor->document()->documentMargin();
    return qCeil(text) + editor->gutter()->width() + editor->verticalScrollBar()->sizeHint().width() + 2 * editor->frameWidth();
}

// 一級一級放大到 pointSize；ThemeManager 的縮放只在這次執行有效，不寫入設定
// Zoom in step by step up to pointSize; ThemeManager's zoom lasts for this run only and is never saved.
void zoomEditorTo(int pointSize) {
    ThemeManager& theme = ThemeManager::instance();
    for (int step = 0; step < kMaxZoomSteps && theme.editorFont().pointSize() < pointSize; ++step) {
        const int before = theme.zoom();
        theme.zoomIn();
        if (theme.zoom() == before) {
            return;
        }
    }
}

void restoreEditorZoom(int zoom) {
    ThemeManager& theme = ThemeManager::instance();
    for (int step = 0; step < kMaxZoomSteps && theme.zoom() != zoom; ++step) {
        const int before = theme.zoom();
        if (theme.zoom() > zoom) {
            theme.zoomOut();
        } else {
            theme.zoomIn();
        }
        if (theme.zoom() == before) {
            return;
        }
    }
}

}  // namespace

void MainWindow::addViewModeActions(QMenu* view) {
    // 和 PyCharm 一樣沒有預設快捷鍵；Esc 也不會離開模式，再選一次同一個動作才會
    // As in PyCharm there are no default shortcuts, and Esc never leaves a mode: choosing the action again does.
    const auto add = [this, view](const QString& text, const char* name, ViewMode mode) {
        QAction* action = addAction(view, text, QKeySequence(), [this, mode] { toggleViewMode(mode); });
        action->setObjectName(QLatin1StringView(name));
        action->setCheckable(true);
        action->setProperty(kViewModeProperty, static_cast<int>(mode));
    };
    add(tr("Toggle Presentation Mode"), "viewModePresentation", ViewMode::Presentation);
    add(tr("Toggle Distraction Free Mode"), "viewModeDistractionFree", ViewMode::DistractionFree);
    add(tr("Toggle Zen Mode"), "viewModeZen", ViewMode::Zen);
    add(tr("Toggle Full Screen"), "viewModeFullScreen", ViewMode::FullScreen);
    installEventFilter(new CloseNotifier(this, [this] {
        if (viewMode_ == ViewMode::Normal) {
            return;
        }
        // 關閉時存下的必須是平常的版面；使用者取消關閉、視窗還在時再回到模式
        // What the close saves must be the ordinary layout; if the user cancels and the window stays, the mode returns.
        const ViewMode mode = viewMode_;
        leaveViewMode();
        QTimer::singleShot(0, this, [this, mode] {
            if (isVisible() && viewMode_ == ViewMode::Normal) {
                toggleViewMode(mode);
            }
        });
    }));
    // 新開的分頁、分割出來的群組、改過的選項或字型：收起新的列並重算置中的欄寬（排隊執行，編輯器先套好）
    // New tabs, a new split group, changed options or font: hide the new bars and recompute the centred column
    // (queued, so the editors apply the change first).
    const auto refresh = [this] {
        if (hidesChrome()) {
            hideEditorChrome();
            centreEditorColumn();
        }
    };
    connect(tabs_, &QTabWidget::currentChanged, this, refresh, Qt::QueuedConnection);
    connect(split_, &EditorSplitGroups::activeChanged, this, refresh, Qt::QueuedConnection);
    connect(decorations_, &EditorDecorations::optionsChanged, this, refresh, Qt::QueuedConnection);
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, this, refresh, Qt::QueuedConnection);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, refresh, Qt::QueuedConnection);
}

void MainWindow::toggleViewMode(ViewMode mode) {
    // 換模式一定先完整還原，再進入新的模式；歡迎畫面沒有編輯器，不進入
    // Switching always restores fully before entering the new mode; the welcome screen has no editor to focus on.
    const ViewMode previous = viewMode_;
    leaveViewMode();
    const bool welcome = welcome_ != nullptr && welcome_->isVisibleTo(this);
    if (previous != mode && !welcome) {
        enterViewMode(mode);
    }
    syncViewModeActions();
}

void MainWindow::enterViewMode(ViewMode mode) {
    viewModeSnapshot_ = {};
    viewModeSnapshot_.layout = saveState();
    viewModeSnapshot_.windowState = windowState();
    viewModeSnapshot_.editorZoom = ThemeManager::instance().zoom();
    viewModeSnapshot_.columnLimit = split_->splitter()->maximumWidth();
    viewModeSnapshot_.centralFill = centralWidget()->autoFillBackground();
    viewMode_ = mode;
    if (hidesChrome()) {
        hideViewChrome();
    }
    if (mode == ViewMode::Presentation) {
        zoomEditorTo(std::max(kPresentationPointSize, ThemeManager::instance().editorFont().pointSize()));
    }
    if (mode != ViewMode::DistractionFree) {
        setWindowState(windowState() | Qt::WindowFullScreen);
    }
    if (hidesChrome()) {
        centreEditorColumn();
    }
}

void MainWindow::leaveViewMode() {
    if (viewMode_ == ViewMode::Normal) {
        return;
    }
    const bool chrome = hidesChrome();
    const bool presentation = viewMode_ == ViewMode::Presentation;
    viewMode_ = ViewMode::Normal;
    setWindowState(viewModeSnapshot_.windowState);
    if (presentation) {
        restoreEditorZoom(viewModeSnapshot_.editorZoom);
    }
    if (chrome) {
        restoreTemporaryLayout(viewModeSnapshot_.layout);
        for (const QPointer<QWidget>& bar : std::as_const(viewModeSnapshot_.hiddenBars)) {
            if (bar != nullptr) {
                bar->show();
            }
        }
        // 行號、執行標記與導覽列照目前的選項重新套用，模式裡改過的選項也一起生效
        // Line numbers, run markers and breadcrumbs follow the current options again, including any changed meanwhile.
        for (EditorDecor* decor : findChildren<EditorDecor*>()) {
            decor->apply(decorations_->options());
        }
        centreEditorColumn();
    }
    viewModeSnapshot_ = {};
}

void MainWindow::hideViewChrome() {
    // 工具視窗的顯示狀態在 saveState 裡，離開時一起還原 / Tool window visibility is in saveState and comes back with it.
    for (QDockWidget* dock : findChildren<QDockWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
        dock->hide();
    }
    for (QToolBar* toolbar : findChildren<QToolBar*>(QString(), Qt::FindDirectChildrenOnly)) {
        hideAndRemember(toolbar, this, viewModeSnapshot_.hiddenBars);
    }
    hideAndRemember(statusBar(), this, viewModeSnapshot_.hiddenBars);
    hideEditorChrome();
}

void MainWindow::hideEditorChrome() {
    // 像 PyCharm 的專注模式：行號區只留摺疊與中斷點，沒有行號、執行標記與導覽列
    // As PyCharm's Distraction Free Mode: the gutter keeps folding and breakpoints, without line numbers,
    // run markers or breadcrumbs.
    for (EditorDecor* decor : findChildren<EditorDecor*>()) {
        auto* editor = qobject_cast<CodeEditor*>(decor->parent());
        if (editor == nullptr) {
            continue;
        }
        editor->setLineNumbersVisible(false);
        if (RunGutter* gutter = decor->runGutter()) {
            gutter->setEnabled(false);
        }
        decor->breadcrumbs()->hide();
        editor->refreshViewportMargins();
    }
    QList<QTabWidget*> groups = split_->splitter()->findChildren<QTabWidget*>(QString(), Qt::FindDirectChildrenOnly);
    if (!groups.contains(tabs_)) {
        groups.append(tabs_);
    }
    for (QTabWidget* group : std::as_const(groups)) {
        hideAndRemember(group->tabBar(), this, viewModeSnapshot_.hiddenBars);
    }
}

void MainWindow::centreEditorColumn() {
    QSplitter* area = split_->splitter();
    QWidget* central = centralWidget();
    if (!hidesChrome()) {
        area->setMaximumWidth(viewModeSnapshot_.columnLimit > 0 ? viewModeSnapshot_.columnLimit : QWIDGETSIZE_MAX);
        central->layout()->setAlignment(area, Qt::Alignment());
        central->setAutoFillBackground(viewModeSnapshot_.centralFill);
        // 空的調色盤代表改回繼承，之後換主題照常跟著變 / An empty palette means inherit again, so theme changes follow.
        central->setPalette(QPalette());
        return;
    }
    // 編輯區限制成右邊界寬的一欄並水平置中；兩旁用編輯器的底色，看起來是同一張紙
    // The editor area is limited to a right-margin-wide column, centred; both sides take the editor
    // background so it reads as one sheet.
    const int panes = split_->isSplit() && split_->orientation() == Qt::Horizontal ? 2 : 1;
    area->setMaximumWidth(panes * editorColumnWidth(currentEditor(), decorations_->options().rightMargin, this));
    central->layout()->setAlignment(area, Qt::AlignHCenter);
    QPalette palette = central->palette();
    palette.setColor(QPalette::Window, currentTheme().editorBackground);
    central->setPalette(palette);
    central->setAutoFillBackground(true);
}

void MainWindow::syncViewModeActions() {
    for (QAction* action : findChildren<QAction*>()) {
        const QVariant mode = action->property(kViewModeProperty);
        if (mode.isValid()) {
            action->setChecked(mode.toInt() == static_cast<int>(viewMode_));
        }
    }
    // 簡報與禪模式不跳通知泡泡，通知照樣進工具視窗 / Presentation and Zen modes show no balloons; notifications
    // still reach the tool window.
    if (NotificationCenter* center = NotificationCenter::of(this)) {
        center->setQuiet(viewMode_ == ViewMode::Presentation || viewMode_ == ViewMode::Zen);
    }
}

}  // namespace je
