#include "ui/ToolWindows.h"

#include "core/Settings.h"
#include "ui/Theme.h"
#include "ui/ToolDock.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QApplication>
#include <QHash>
#include <QMainWindow>
#include <QMenu>
#include <QPainter>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>

#include <algorithm>

namespace je {

namespace {

constexpr int kStripeIcon = 19;
constexpr int kStripeButton = 32;
constexpr int kBadgeSize = 7;
constexpr int kBadgeInset = 4;
constexpr int kSideWidth = 360;
constexpr int kSideComfort = 280;
constexpr int kSideMinimumWidth = 200;
constexpr int kBottomMinimumHeight = 90;
// 打開右側時最多佔視窗的這個比例，編輯器才不會被擠到看不見 / When opened, the right side takes at most this share of the window,
// so the editor is never squeezed out.
constexpr double kSideShare = 0.42;
constexpr char kLayoutKey[] = "window/toolWindows";

IconId iconFor(const QString& id) {
    static const QHash<QString, IconId> icons = {
        {QStringLiteral("project"), IconId::Folder}, {QStringLiteral("commit"), IconId::Commit},
        {QStringLiteral("structure"), IconId::Structure}, {QStringLiteral("bookmarks"), IconId::Bookmark},
        {QStringLiteral("problems"), IconId::Problems}, {QStringLiteral("run"), IconId::Run},
        {QStringLiteral("find"), IconId::Find}, {QStringLiteral("usages"), IconId::Usages},
        {QStringLiteral("debug"), IconId::Debug}, {QStringLiteral("tests"), IconId::Tests},
        {QStringLiteral("terminal"), IconId::Terminal}, {QStringLiteral("log"), IconId::Log},
        {QStringLiteral("todo"), IconId::Todo}, {QStringLiteral("coverage"), IconId::Coverage},
        {QStringLiteral("git"), IconId::Branch}, {QStringLiteral("services"), IconId::Services},
        {QStringLiteral("endpoints"), IconId::Endpoints}, {QStringLiteral("http"), IconId::Http},
        {QStringLiteral("notifications"), IconId::Bell}, {QStringLiteral("packages"), IconId::Package},
        {QStringLiteral("charts"), IconId::Chart}, {QStringLiteral("profiler"), IconId::Profiler},
        {QStringLiteral("pullRequests"), IconId::PullRequest}, {QStringLiteral("remoteHosts"), IconId::Remote},
        {QStringLiteral("microPython"), IconId::Chip}, {QStringLiteral("jsonPath"), IconId::Braces},
        {QStringLiteral("database"), IconId::Database}, {QStringLiteral("assistant"), IconId::Sparkle},
        {QStringLiteral("learn"), IconId::Learn}, {QStringLiteral("diagram"), IconId::Diagram},
        {QStringLiteral("hierarchy"), IconId::Hierarchy}, {QStringLiteral("plots"), IconId::Plot},
        {QStringLiteral("dataView"), IconId::Table}, {QStringLiteral("review"), IconId::Eye},
        {QStringLiteral("agents"), IconId::Agent}, {QStringLiteral("tasks"), IconId::Clock},
    };
    return icons.value(id, IconId::Panel);
}

// 選單文字去掉助記符、省略號與固定寫在文字裡的快捷鍵 / Menu text without the mnemonic, the ellipsis and any key written into it.
QString plainTitle(const QAction* action) {
    QString text = action->text().section(u'\t', 0, 0).remove(u'&');
    return text.endsWith(u'…') ? text.chopped(1) : text;
}

QToolBar* makeStripe(const QString& title, const char* name, QMainWindow* window) {
    auto* stripe = new QToolBar(title, window);
    stripe->setObjectName(QLatin1StringView(name));
    stripe->setMovable(false);
    stripe->setContextMenuPolicy(Qt::PreventContextMenu);
    stripe->setIconSize(QSize(scaled(kStripeIcon), scaled(kStripeIcon)));
    return stripe;
}

}  // namespace

StripeButton::StripeButton(QWidget* parent) : QToolButton(parent) {
    setAutoRaise(true);
    setCheckable(true);
    setFocusPolicy(Qt::TabFocus);
    setContextMenuPolicy(Qt::CustomContextMenu);
}

QSize StripeButton::sizeHint() const {
    return {scaled(kStripeButton), scaled(kStripeButton)};
}

void StripeButton::setBadge(std::optional<IconTone> badge) {
    if (badge_ != badge) {
        badge_ = badge;
        update();
    }
}

void StripeButton::paintEvent(QPaintEvent* event) {
    QToolButton::paintEvent(event);
    if (!badge_) {
        return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const int side = scaled(kBadgeSize);
    const int inset = scaled(kBadgeInset);
    // 外圈用視窗底色，圓點才會和圖示的線條分開 / A ring in the window colour separates the dot from the icon's lines.
    painter.setPen(QPen(currentTheme().windowBackground, 1.5));
    painter.setBrush(toneColor(*badge_));
    painter.drawEllipse(QRectF(width() - side - inset, inset, side, side));
}

ToolWindows::ToolWindows(QMainWindow* window)
    : QObject(window), window_(window), layout_(openSettings()->value(QLatin1StringView(kLayoutKey)).toStringList()) {
    createStripes();
    createSharedArea(ToolSide::Bottom, "ToolsDock", tr("Tools"));
    createSharedArea(ToolSide::Right, "SideToolsDock", tr("Side Tools"));
}

void ToolWindows::createStripes() {
    left_ = makeStripe(tr("Tool Windows"), "ActivityBar", window_);
    right_ = makeStripe(tr("Tool Windows (Right)"), "RightActivityBar", window_);
    window_->addToolBar(Qt::LeftToolBarArea, left_);
    window_->addToolBar(Qt::RightToolBarArea, right_);
    more_ = new QToolButton(left_);
    more_->setObjectName(QStringLiteral("moreToolWindows"));
    more_->setAutoRaise(true);
    more_->setIcon(icon(IconId::More));
    more_->setToolTip(tr("More Tool Windows"));
    more_->setAccessibleName(more_->toolTip());
    more_->setPopupMode(QToolButton::InstantPopup);
    more_->setFocusPolicy(Qt::TabFocus);
    more_->setFixedSize(scaled(kStripeButton), scaled(kStripeButton));
    moreMenu_ = new QMenu(more_);
    more_->setMenu(moreMenu_);
    connect(moreMenu_, &QMenu::aboutToShow, this, &ToolWindows::fillMoreMenu);
    moreSlot_ = left_->addWidget(more_);
    // 左側的停駐窗在上半部，下方共用區的在下半部 / Left-hand docks sit at the top, those of the bottom area at the bottom.
    auto* spacer = new QWidget(left_);
    spacer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    left_->addWidget(spacer);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this] {
        for (QToolBar* stripe : {left_, right_}) {
            stripe->setIconSize(QSize(scaled(kStripeIcon), scaled(kStripeIcon)));
        }
        more_->setFixedSize(scaled(kStripeButton), scaled(kStripeButton));
    });
}

void ToolWindows::createSharedArea(ToolSide side, const char* name, const QString& title) {
    auto* dock = new ToolDock(title, window_);
    dock->setObjectName(QLatin1StringView(name));
    auto* tabs = new QTabWidget(dock);
    tabs->setDocumentMode(true);
    // 名稱在標題列、切換靠圖示列，分頁列就不重複顯示 / The title row names the page and the stripes switch it, so the
    // tab row is not shown twice.
    tabs->tabBar()->hide();
    // 明確的下限取代頁面自己的下限：再寬的頁面也不會把整個視窗撐大 / An explicit minimum overrides the pages' own, so a wide page
    // never stretches the whole window.
    if (side == ToolSide::Right) {
        tabs->setMinimumWidth(scaled(kSideMinimumWidth));
    } else {
        tabs->setMinimumSize(1, scaled(kBottomMinimumHeight));
    }
    dock->setWidget(tabs);
    window_->addDockWidget(side == ToolSide::Right ? Qt::RightDockWidgetArea : Qt::BottomDockWidgetArea, dock);
    dock->hide();
    dock->optionsButton()->show();
    (side == ToolSide::Right ? sideDock_ : bottomDock_) = dock;
    (side == ToolSide::Right ? sideTabs_ : bottomTabs_) = tabs;
    connect(dock->optionsButton(), &QToolButton::clicked, this, [this, side] { showOptions(side); });
    connect(tabs, &QTabWidget::currentChanged, this, [this, side](int index) {
        updateHeading(side);
        // 最後一頁被移走時，空的共用區不留在畫面上 / Once its last page leaves, an empty area does not stay on screen.
        if (index < 0) {
            this->dock(side)->hide();
        }
        refreshLater();
    });
    watch(dock);
}

QTabWidget* ToolWindows::tabs(ToolSide side) const {
    return side == ToolSide::Right ? sideTabs_ : bottomTabs_;
}

ToolDock* ToolWindows::dock(ToolSide side) const {
    return side == ToolSide::Right ? sideDock_ : bottomDock_;
}

void ToolWindows::watch(QDockWidget* dock) {
    // 開關的狀態就是停駐窗自己的動作；不管從選單、快捷鍵還是還原版面打開都會經過這裡
    // A dock's own action carries its state, so menus, shortcuts and restored layouts all pass through here.
    connect(dock->toggleViewAction(), &QAction::toggled, this, [this, dock = QPointer<QDockWidget>(dock)](bool shown) {
        refreshLater();
        if (shown) {
            QMetaObject::invokeMethod(this, [this, dock] {
                if (dock != nullptr && !dock->isHidden()) {
                    keepOnlyVisible(dock);
                }
            }, Qt::QueuedConnection);
        }
    });
}

QDockWidget* ToolWindows::frontOf(const QList<QDockWidget*>& stacked) const {
    // QMainWindow 沒有公開哪一個停駐窗在最上層；它的分頁列在 tabData 裡放停駐窗的位址，視窗還沒顯示時也讀得到
    // QMainWindow does not expose which dock is in front; its tab bars keep the dock's address in tabData, which is
    // readable before the window is shown.
    for (const QTabBar* bar : window_->findChildren<QTabBar*>(QString(), Qt::FindDirectChildrenOnly)) {
        const quintptr current = bar->tabData(bar->currentIndex()).value<quintptr>();
        for (QDockWidget* dock : stacked) {
            if (current == reinterpret_cast<quintptr>(dock)) {
                return dock;
            }
        }
    }
    return stacked.constFirst();
}

void ToolWindows::settleRestoredLayout() {
    for (QDockWidget* dock : window_->findChildren<QDockWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (dock->isHidden()) {
            continue;
        }
        QList<QDockWidget*> stacked{dock};
        for (QDockWidget* other : window_->tabifiedDockWidgets(dock)) {
            if (!other->isHidden()) {
                stacked.append(other);
            }
        }
        if (stacked.size() > 1) {
            keepOnlyVisible(frontOf(stacked));
        }
    }
}

void ToolWindows::keepOnlyVisible(QDockWidget* shown) {
    // 疊在一起的停駐窗只留剛打開的那個，不出現第二層分頁列；使用者拖成上下並排的不受影響
    // Of docks stacked in one place only the one just opened stays, so no second tab row appears; docks the user
    // arranged side by side are left alone.
    for (QDockWidget* other : window_->tabifiedDockWidgets(shown)) {
        if (!other->isHidden()) {
            other->hide();
        }
    }
}

ToolWindows::Tool& ToolWindows::toolFor(const QString& id) {
    const auto found = std::find_if(tools_.begin(), tools_.end(), [&id](const Tool& tool) { return tool.id == id; });
    if (found != tools_.end()) {
        return *found;
    }
    // 依固定順序插入，按鈕、分頁與「更多」選單都照這個順序 / Inserted in the fixed order that buttons, pages and the More menu follow.
    const auto place = std::find_if(tools_.begin(), tools_.end(), [this, &id](const Tool& tool) { return layout_.order(tool.id) > layout_.order(id); });
    auto tool = tools_.insert(place, Tool{});
    tool->id = id;
    placeButton(*tool);
    return *tool;
}

StripeButton* ToolWindows::makeButton(const QString& id) {
    auto* button = new StripeButton(left_);
    button->setObjectName(QStringLiteral("tool.") + id);
    button->setIcon(icon(iconFor(id)));
    connect(button, &QToolButton::clicked, this, [this, id] { toggle(id); });
    connect(button, &QWidget::customContextMenuRequested, this, [this, id, button](const QPoint& where) {
        showButtonMenu(id, button->mapToGlobal(where));
    });
    return button;
}

void ToolWindows::placeButton(Tool& tool) {
    const ToolSide side = layout_.side(tool.id);
    QToolBar* stripe = side == ToolSide::Right ? right_ : left_;
    // 插在同一側下一個按鈕的前面；左側的最後一個後面是「更多」 / Before the next button of the same side; the left group
    // ends at More.
    QAction* before = side == ToolSide::Left ? moreSlot_ : nullptr;
    for (const Tool& other : std::as_const(tools_)) {
        if (other.slot != nullptr && other.id != tool.id && layout_.side(other.id) == side && layout_.order(other.id) > layout_.order(tool.id)) {
            before = other.slot;
            break;
        }
    }
    const std::optional<IconTone> badge = tool.button != nullptr ? tool.button->badge() : std::nullopt;
    if (tool.slot != nullptr) {
        // 工具列的元件屬於它的動作，換列就換一顆新按鈕；搬移可能正由舊按鈕的選單觸發，所以稍後才刪
        // A toolbar's widget belongs to its action, so moving makes a new button. The old one's own menu may have asked
        // for the move, hence the deferred deletion.
        tool.slot->setVisible(false);
        for (QToolBar* other : {left_, right_}) {
            other->removeAction(tool.slot);
        }
        tool.slot->deleteLater();
    }
    tool.button = makeButton(tool.id);
    tool.button->setBadge(badge);
    tool.slot = stripe->insertWidget(before, tool.button);
    refreshLater();
}

void ToolWindows::addDock(const QString& id, QDockWidget* dock) {
    Tool& tool = toolFor(id);
    tool.dock = dock;
    tool.title = dock->windowTitle();
    if (tool.opener == nullptr) {
        tool.opener = dock->toggleViewAction();
        connect(tool.opener, &QAction::changed, this, &ToolWindows::refreshLater);
    }
    watch(dock);
    refreshLater();
}

void ToolWindows::addPanel(const QString& id, QWidget* panel, const QString& title) {
    Tool& tool = toolFor(id);
    tool.panel = panel;
    tool.title = title;
    insertPanel(tool);
    refreshLater();
}

void ToolWindows::insertPanel(const Tool& tool) {
    QTabWidget* home = tabs(layout_.side(tool.id));
    int position = 0;
    for (const Tool& other : std::as_const(tools_)) {
        if (other.id == tool.id) {
            break;
        }
        position += other.panel != nullptr && home->indexOf(other.panel) >= 0 ? 1 : 0;
    }
    home->insertTab(position, tool.panel, icon(iconFor(tool.id)), tool.title);
}

void ToolWindows::link(const QString& id, QAction* action, const QString& title) {
    Tool& tool = toolFor(id);
    tool.opener = action;
    if (tool.title.isEmpty()) {
        tool.title = title.isEmpty() ? plainTitle(action) : title;
    }
    connect(action, &QAction::changed, this, &ToolWindows::refreshLater);
    refreshLater();
}

const ToolWindows::Tool* ToolWindows::toolOf(const QWidget* panel) const {
    const auto found = std::find_if(tools_.cbegin(), tools_.cend(), [panel](const Tool& tool) { return tool.panel == panel; });
    return panel != nullptr && found != tools_.cend() ? &*found : nullptr;
}

bool ToolWindows::owns(const QWidget* panel) const {
    return toolOf(panel) != nullptr;
}

QTabWidget* ToolWindows::homeOf(const QWidget* panel) const {
    for (QTabWidget* tabs : {bottomTabs_, sideTabs_}) {
        if (tabs->indexOf(panel) >= 0) {
            return tabs;
        }
    }
    return nullptr;
}

bool ToolWindows::reveal(QWidget* panel) {
    QTabWidget* home = homeOf(panel);
    if (home == nullptr) {
        return false;
    }
    home->setCurrentWidget(panel);
    ToolDock* target = home == sideTabs_ ? sideDock_ : bottomDock_;
    const bool opening = target->isHidden();
    target->show();
    if (opening && target == sideDock_ && !target->isFloating()) {
        const int width = target->width();
        if (width < scaled(kSideComfort) || width > window_->width() * kSideShare) {
            const int most = qRound(window_->width() * kSideShare);
            window_->resizeDocks({target}, {std::min(scaled(kSideWidth), most)}, Qt::Horizontal);
        }
    }
    target->raise();
    return true;
}

bool ToolWindows::isShowing(const QWidget* panel) const {
    const QTabWidget* home = homeOf(panel);
    return home != nullptr && home->currentWidget() == panel && !(home == sideTabs_ ? sideDock_ : bottomDock_)->isHidden();
}

void ToolWindows::conceal(const QWidget* panel) {
    if (const QTabWidget* home = homeOf(panel)) {
        (home == sideTabs_ ? sideDock_ : bottomDock_)->hide();
    }
}

void ToolWindows::takeBack(QWidget* panel) {
    if (const Tool* tool = toolOf(panel); tool != nullptr && homeOf(panel) == nullptr) {
        insertPanel(*tool);
    }
}

QWidget* ToolWindows::currentPanel() const {
    const QWidget* focus = QApplication::focusWidget();
    const bool right = !sideDock_->isHidden() && (sideDock_->isAncestorOf(focus) || bottomDock_->isHidden());
    return (right ? sideTabs_ : bottomTabs_)->currentWidget();
}

void ToolWindows::hideActive() {
    for (QWidget* widget = QApplication::focusWidget(); widget != nullptr; widget = widget->parentWidget()) {
        if (auto* dock = qobject_cast<QDockWidget*>(widget)) {
            dock->hide();
            return;
        }
    }
    (bottomDock_->isHidden() ? sideDock_ : bottomDock_)->hide();
}

void ToolWindows::setBadge(const QString& id, std::optional<IconTone> badge) {
    toolFor(id).button->setBadge(badge);
}

void ToolWindows::toggle(const QString& id) {
    const Tool tool = toolFor(id);
    if (tool.dock != nullptr) {
        tool.dock->toggleViewAction()->trigger();
        return;
    }
    if (isOpen(tool)) {
        conceal(tool.panel);
    } else if (tool.opener != nullptr) {
        tool.opener->trigger();
    } else {
        reveal(tool.panel);
    }
    // 按下可核取的按鈕會先改自己的狀態，不管結果如何都照實際情況再更新一次
    // A checkable button flips itself on a click, so its state is always set again from what really happened.
    refreshLater();
}

bool ToolWindows::isOpen(const Tool& tool) const {
    return tool.dock != nullptr ? !tool.dock->isHidden() : tool.panel != nullptr && isShowing(tool.panel);
}

void ToolWindows::updateHeading(ToolSide side) {
    const Tool* tool = toolOf(tabs(side)->currentWidget());
    dock(side)->setHeading(tool != nullptr ? tool->title : QString());
}

void ToolWindows::refreshLater() {
    if (refreshPending_) {
        return;
    }
    refreshPending_ = true;
    QMetaObject::invokeMethod(this, &ToolWindows::refresh, Qt::QueuedConnection);
}

void ToolWindows::refresh() {
    refreshPending_ = false;
    for (const Tool& tool : std::as_const(tools_)) {
        const bool open = isOpen(tool);
        tool.button->setChecked(open);
        tool.slot->setVisible(open || layout_.isPinned(tool.id));
        const QString keys = tool.opener != nullptr ? tool.opener->shortcut().toString(QKeySequence::NativeText) : QString();
        tool.button->setToolTip(keys.isEmpty() ? tool.title : tool.title + QStringLiteral("  ") + keys);
        tool.button->setAccessibleName(tool.title);
    }
}

void ToolWindows::saveLayout() const {
    const QStringList lines = layout_.save();
    const auto settings = openSettings();
    if (lines.isEmpty()) {
        settings->remove(QLatin1StringView(kLayoutKey));
    } else {
        settings->setValue(QLatin1StringView(kLayoutKey), lines);
    }
}

void ToolWindows::setPinned(const QString& id, bool pinned) {
    layout_.setPinned(id, pinned);
    saveLayout();
    refreshLater();
}

void ToolWindows::moveTo(const QString& id, ToolSide side) {
    Tool& tool = toolFor(id);
    const bool open = isOpen(tool);
    QTabWidget* home = homeOf(tool.panel);
    layout_.setSide(id, side);
    saveLayout();
    placeButton(tool);
    if (home != nullptr) {
        home->removeTab(home->indexOf(tool.panel));
        insertPanel(tool);
        if (open) {
            reveal(tool.panel);
        }
    }
}

void ToolWindows::showButtonMenu(const QString& id, const QPoint& where) {
    QMenu menu(window_);
    const bool pinned = layout_.isPinned(id);
    menu.addAction(pinned ? tr("Remove from Sidebar") : tr("Keep in Sidebar"), this, [this, id, pinned] { setPinned(id, !pinned); });
    const ToolSide side = layout_.side(id);
    if (side != ToolSide::Left && toolFor(id).dock == nullptr) {
        const bool right = side == ToolSide::Right;
        menu.addAction(right ? tr("Move to Bottom") : tr("Move to Right Side"), this,
                       [this, id, right] { moveTo(id, right ? ToolSide::Bottom : ToolSide::Right); });
    }
    menu.exec(where);
}

void ToolWindows::showOptions(ToolSide side) {
    QWidget* panel = tabs(side)->currentWidget();
    const Tool* tool = toolOf(panel);
    if (tool == nullptr) {
        return;
    }
    const QString id = tool->id;
    QMenu menu(window_);
    emit optionsRequested(&menu, panel);
    menu.addSeparator();
    const bool right = side == ToolSide::Right;
    menu.addAction(right ? tr("Move to Bottom") : tr("Move to Right Side"), this,
                   [this, id, right] { moveTo(id, right ? ToolSide::Bottom : ToolSide::Right); });
    const bool pinned = layout_.isPinned(id);
    menu.addAction(pinned ? tr("Remove from Sidebar") : tr("Keep in Sidebar"), this, [this, id, pinned] { setPinned(id, !pinned); });
    const QToolButton* button = dock(side)->optionsButton();
    menu.exec(button->mapToGlobal(QPoint(0, button->height())));
}

void ToolWindows::fillMoreMenu() {
    // 只列圖示列上沒有的，清單才短；全部的工具視窗都在檢視選單 / Only those not on a stripe, which keeps the list short; the View
    // menu has them all.
    moreMenu_->clear();
    std::optional<ToolSide> previous;
    for (const Tool& tool : std::as_const(tools_)) {
        if (tool.slot->isVisible()) {
            continue;
        }
        const ToolSide side = layout_.side(tool.id);
        if (previous && *previous != side) {
            moreMenu_->addSeparator();
        }
        previous = side;
        const QString keys = tool.opener != nullptr ? tool.opener->shortcut().toString(QKeySequence::NativeText) : QString();
        QAction* action = moreMenu_->addAction(icon(iconFor(tool.id)), keys.isEmpty() ? tool.title : tool.title + u'\t' + keys);
        connect(action, &QAction::triggered, this, [this, id = tool.id] {
            if (!isOpen(toolFor(id))) {
                toggle(id);
            }
        });
    }
}

}  // namespace je
