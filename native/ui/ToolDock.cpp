#include "ui/ToolDock.h"

#include "core/UiTones.h"
#include "ui/ElidingLabel.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"
#include "ui/WindowChrome.h"

#include <QAction>
#include <QBoxLayout>
#include <QEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScopedValueRollback>
#include <QStackedWidget>
#include <QToolButton>

namespace je {

namespace {

// 以 16 像素行高設計的尺寸 / Sizes designed at a 16-pixel line height.
constexpr int kRadius = 8;
constexpr int kInset = 3;
constexpr int kTitleHeight = 32;
constexpr int kTitleButton = 24;
constexpr int kTitleIcon = 15;
constexpr int kTitlePadding = 9;
// 島的底色和視窗底色太接近時才需要一圈細線 / Only an island close to the window colour needs an outline.
constexpr double kSeparateContrast = 1.12;

}  // namespace

namespace island {

int inset() {
    return scaled(kInset);
}

QMargins margins() {
    const int side = inset();
    return {side, side, side, side};
}

void paint(QPainter* painter, const QRectF& rect, const QColor& fill) {
    const Theme& theme = currentTheme();
    const bool outlined = contrastRatio(fill.rgb() & RGB_MASK, theme.windowBackground.rgb() & RGB_MASK) < kSeparateContrast;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(fill);
    painter->setPen(outlined ? QPen(theme.border, 1) : QPen(Qt::NoPen));
    const qreal edge = outlined ? 0.5 : 0.0;
    painter->drawRoundedRect(rect.adjusted(edge, edge, -edge, -edge), scaled(kRadius), scaled(kRadius));
    painter->restore();
}

}  // namespace island

IslandFrame::IslandFrame(QWidget* parent) : QWidget(parent) {
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, qOverload<>(&QWidget::update));
}

void IslandFrame::setPages(QStackedWidget* pages) {
    pages_ = pages;
    if (pages_ != nullptr) {
        pages_->installEventFilter(this);
        connect(pages_, &QStackedWidget::currentChanged, this, qOverload<>(&QWidget::update));
    }
}

bool IslandFrame::eventFilter(QObject* watched, QEvent* event) {
    if (watched == pages_ && (event->type() == QEvent::Move || event->type() == QEvent::Resize)) {
        update();
    }
    return QWidget::eventFilter(watched, event);
}

void IslandFrame::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::StyleChange && layout() != nullptr) {
        layout()->setContentsMargins(island::margins());
    }
}

void IslandFrame::paintEvent(QPaintEvent*) {
    // 專注模式把整塊填成編輯器底色，歡迎畫面收起分頁群組，這兩種情況都不畫島
    // Distraction Free fills the whole area itself and the welcome screen hides the tab group; neither shows an island.
    if (autoFillBackground() || (pages_ != nullptr && !pages_->parentWidget()->isVisibleTo(this))) {
        return;
    }
    const Theme& theme = currentTheme();
    QPainter painter(this);
    island::paint(&painter, rect(), theme.panelBackground);
    if (pages_ == nullptr || pages_->count() == 0 || !pages_->isVisibleTo(this)) {
        return;
    }
    const int top = pages_->mapTo(this, QPoint(0, 0)).y();
    painter.setClipRect(0, top, width(), height() - top);
    island::paint(&painter, rect(), theme.editorBackground);
}

ToolDock::ToolDock(const QString& title, QWidget* parent) : QDockWidget(title, parent) {
    createTitleBar();
    updateMetrics();
    updateTitle();
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, qOverload<>(&QWidget::update));
    connect(this, &QDockWidget::windowTitleChanged, this, &ToolDock::updateTitle);
    // 浮動時是一個沒有系統外框的視窗，由系統修圓角 / Floating, it is a window without a system frame; the system rounds it.
    connect(this, &QDockWidget::topLevelChanged, this, [this](bool floating) {
        auto* owner = parentWidget();
        if (floating) {
            if (owner) {
                owner->installEventFilter(this);
            }
            chrome::roundPopup(this);
        } else if (owner) {
            owner->removeEventFilter(this);
            if (showWithWindow_) {
                show();
            }
        }
        update();
    });
}

void ToolDock::restorePlacement(const std::function<void()>& restore) {
    {
        QScopedValueRollback guard(restoring_, true);
        restore();
    }
    if (!restoring_ && showWithWindow_) {
        show();
    }
}

void ToolDock::setVisible(bool visible) {
    // Qt 還原浮動視窗時，主視窗可能還沒顯示，甚至要留在系統匣。
    // Qt can restore a floating tool before its window opens, including a launch into the tray.
    const auto* owner = parentWidget();
    showWithWindow_ = visible && isFloating() && owner && (restoring_ || !owner->isVisible() || owner->isMinimized());
    QDockWidget::setVisible(visible && !showWithWindow_);
}

bool ToolDock::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget()) {
        const auto type = event->type();
        if (type == QEvent::Hide && isVisible()) {
            showWithWindow_ = true;
            QDockWidget::setVisible(false);
        } else if (showWithWindow_ && (type == QEvent::Show || type == QEvent::WindowStateChange)) {
            // 最小化啟動後還原時，Qt 可能只送出狀態變更。
            // Restoring a window that started minimized may only send a state change.
            show();
        }
    }
    return QDockWidget::eventFilter(watched, event);
}

QAction* ToolDock::menuAction() {
    if (!menuAction_) {
        // Qt 的開關會關掉被其他分頁蓋住的工具。快捷鍵應先把它帶到前面。
        // Qt's toggle closes a covered tab. A shortcut should bring it to the front first.
        menuAction_ = new QAction(windowTitle(), this);
        menuAction_->setCheckable(true);
        connect(this, &QDockWidget::visibilityChanged, menuAction_, &QAction::setChecked);
        connect(menuAction_, &QAction::triggered, this, [this](bool showTool) {
            setVisible(showTool);
            if (showTool) {
                raise();
            }
        });
    }
    return menuAction_;
}

void ToolDock::createTitleBar() {
    bar_ = new QWidget(this);
    auto* row = new QHBoxLayout(bar_);
    row->setSpacing(0);
    title_ = new ElidingLabel(bar_);
    title_->setObjectName(QStringLiteral("toolTitle"));
    // 標籤不接滑鼠，拖曳標題列才能移動工具視窗 / The label ignores the mouse, so dragging the row moves the tool window.
    title_->setAttribute(Qt::WA_TransparentForMouseEvents);
    // 只標記字重：字型與大小仍跟著介面字型縮放 / Only the weight is set, so the family and size still follow the UI font.
    QFont weight;
    weight.setWeight(QFont::DemiBold);
    title_->setFont(weight);
    row->addWidget(title_, 1);
    setTitleBarWidget(bar_);
    auto* detach = addTitleButton(IconId::External, tr("Float Tool Window"));
    detach->setObjectName(QStringLiteral("floatTool"));
    connect(detach, &QToolButton::clicked, this, [this] { setFloating(!isFloating()); });
    connect(this, &QDockWidget::topLevelChanged, detach, [detach](bool floating) {
        detach->setIcon(icon(floating ? IconId::Restore : IconId::External, IconTone::Muted));
        detach->setToolTip(floating ? tr("Dock Tool Window") : tr("Float Tool Window"));
        detach->setAccessibleName(detach->toolTip());
    });
    options_ = addTitleButton(IconId::More, tr("Options"));
    options_->hide();
    hide_ = addTitleButton(IconId::Minus, tr("Hide") + QStringLiteral("  Shift+Esc"));
    hide_->setObjectName(QStringLiteral("hideTool"));
    connect(hide_, &QToolButton::clicked, this, &QWidget::hide);
}

QToolButton* ToolDock::addTitleButton(IconId id, const QString& toolTip) {
    auto* button = new QToolButton(bar_);
    button->setAutoRaise(true);
    button->setIcon(icon(id, IconTone::Muted));
    button->setToolTip(toolTip);
    button->setAccessibleName(toolTip.section(QStringLiteral("  "), 0, 0));
    button->setFocusPolicy(Qt::TabFocus);
    button->setFixedSize(scaled(kTitleButton), scaled(kTitleButton));
    button->setIconSize(QSize(scaled(kTitleIcon), scaled(kTitleIcon)));
    auto* row = static_cast<QBoxLayout*>(bar_->layout());
    row->insertWidget(hide_ != nullptr ? row->indexOf(options_) : -1, button);
    return button;
}

void ToolDock::updateTitle() {
    title_->setText(windowTitle());
    title_->setToolTip(title_->text());
}

void ToolDock::updateMetrics() {
    const int side = island::inset();
    setContentsMargins(side, 0, side, side);
    bar_->setFixedHeight(scaled(kTitleHeight));
    // 標題列從外框左緣開始排，右邊少掉兩份內縮，所以左右內距要補回來才會對齊
    // The title row starts at the frame's left edge and is two insets short on the right; the padding evens that out.
    // 停駐窗只看標題列的建議高度，所以高度由上下內距補足 / A dock only asks the title row for its size hint, so the padding makes up the height.
    const int above = (scaled(kTitleHeight) - scaled(kTitleButton)) / 2;
    bar_->layout()->setContentsMargins(scaled(kTitlePadding) + side, above, 0, above);
    for (QToolButton* button : bar_->findChildren<QToolButton*>()) {
        button->setFixedSize(scaled(kTitleButton), scaled(kTitleButton));
        button->setIconSize(QSize(scaled(kTitleIcon), scaled(kTitleIcon)));
    }
}

void ToolDock::changeEvent(QEvent* event) {
    QDockWidget::changeEvent(event);
    if (bar_ != nullptr && (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)) {
        updateMetrics();
    }
}

void ToolDock::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    if (isFloating()) {
        painter.fillRect(rect(), currentTheme().panelBackground);
        return;
    }
    island::paint(&painter, rect(), currentTheme().panelBackground);
}

}  // namespace je
