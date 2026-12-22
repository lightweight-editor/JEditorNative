#pragma once

#include "core/ToolWindowLayout.h"
#include "ui/Icons.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QToolButton>

#include <optional>

class QAction;
class QDockWidget;
class QMainWindow;
class QMenu;
class QTabWidget;
class QToolBar;

namespace je {

class ToolDock;

/// 圖示列上的按鈕；右上角可以點一個小圓點表示狀態（執行中、有錯誤）
/// A button on a stripe, with an optional dot in its corner for a state such as running or having errors.
class StripeButton final : public QToolButton {
public:
    explicit StripeButton(QWidget* parent);
    void setBadge(std::optional<IconTone> badge);
    std::optional<IconTone> badge() const { return badge_; }

protected:
    void paintEvent(QPaintEvent* event) override;
    QSize sizeHint() const override;

private:
    std::optional<IconTone> badge_;
};

/// 主視窗的工具視窗：左右兩條圖示列、下方與右側的共用區，以及每個工具視窗的位置。
/// 每一側一次只顯示一個；按鈕開關它，右鍵可以換邊或從圖示列拿掉。
/// The main window's tool windows: the two icon stripes, the shared areas at the bottom and on the right, and
/// where each tool window lives. Each side shows one at a time; its button toggles it, and a right click moves
/// it to the other side or takes it off the stripe.
class ToolWindows final : public QObject {
    Q_OBJECT

public:
    explicit ToolWindows(QMainWindow* window);

    /// 還原版面之後呼叫：舊版把停駐窗疊成分頁，每一疊只留原本在最上層的那個
    /// Call after restoring a layout: older versions stacked docks as tabs, so each stack keeps only the one in front.
    void settleRestoredLayout();

    QToolBar* leftStripe() const { return left_; }
    /// 下方或右側的共用區 / The shared area at the bottom or on the right.
    QTabWidget* tabs(ToolSide side) const;
    ToolDock* dock(ToolSide side) const;

    /// 自成一個停駐窗的工具視窗（Project、Commit…）/ A tool window that is a dock of its own (Project, Commit…).
    void addDock(const QString& id, QDockWidget* dock);
    /// 共用區裡的一頁；依固定順序插入 / A page of a shared area, inserted in the fixed order.
    void addPanel(const QString& id, QWidget* panel, const QString& title);
    /// 開啟它的選單動作：還沒建立的工具視窗靠它第一次打開，提示也顯示它的快捷鍵
    /// The menu action that opens it. A tool window not yet created opens through it, and the tooltip shows its shortcut.
    void link(const QString& id, QAction* action, const QString& title = {});

    /// 這個元件是不是登記過的頁面 / Whether this widget is a registered page.
    bool owns(const QWidget* panel) const;
    /// 顯示它所在的共用區並切到它；不在共用區（例如移到編輯器分頁）時回傳 false
    /// Show its shared area with it in front; false when it is in neither, such as when open as an editor tab.
    bool reveal(QWidget* panel);
    bool isShowing(const QWidget* panel) const;
    /// 收起它所在的共用區 / Hide the shared area it lives in.
    void conceal(const QWidget* panel);
    /// 它所在的共用區，不在就是 nullptr / The shared area it is in, or nullptr.
    QTabWidget* homeOf(const QWidget* panel) const;
    /// 把離開共用區的頁面放回原來的位置 / Put a page that left the shared areas back in its place.
    void takeBack(QWidget* panel);
    /// 共用區目前的頁面，先看有焦點的那一側 / The current page of a shared area, preferring the side with the focus.
    QWidget* currentPanel() const;
    /// 收起有焦點的工具視窗，沒有就收下方、右側 / Hide the focused tool window, else the bottom one, else the right one.
    void hideActive();
    void setBadge(const QString& id, std::optional<IconTone> badge);

signals:
    /// 標題列的選項選單要打開了，主視窗加上自己的動作 / The title row's menu is about to open; the main window adds its actions.
    void optionsRequested(QMenu* menu, QWidget* panel);

private:
    struct Tool {
        QString id;
        QString title;
        StripeButton* button = nullptr;
        QAction* slot = nullptr;
        QPointer<QAction> opener;
        QPointer<QWidget> panel;
        QPointer<QDockWidget> dock;
    };

    void createStripes();
    void createSharedArea(ToolSide side, const char* name, const QString& title);
    Tool& toolFor(const QString& id);
    const Tool* toolOf(const QWidget* panel) const;
    StripeButton* makeButton(const QString& id);
    void placeButton(Tool& tool);
    void insertPanel(const Tool& tool);
    void toggle(const QString& id);
    bool isOpen(const Tool& tool) const;
    void keepOnlyVisible(QDockWidget* shown);
    QDockWidget* frontOf(const QList<QDockWidget*>& stacked) const;
    void watch(QDockWidget* dock);
    void updateHeading(ToolSide side);
    void refreshLater();
    void refresh();
    void moveTo(const QString& id, ToolSide side);
    void setPinned(const QString& id, bool pinned);
    void saveLayout() const;
    void showButtonMenu(const QString& id, const QPoint& where);
    void showOptions(ToolSide side);
    void fillMoreMenu();

    QMainWindow* window_;
    ToolWindowLayout layout_;
    QList<Tool> tools_;
    QToolBar* left_ = nullptr;
    QToolBar* right_ = nullptr;
    QToolButton* more_ = nullptr;
    QMenu* moreMenu_ = nullptr;
    QAction* moreSlot_ = nullptr;
    ToolDock* bottomDock_ = nullptr;
    ToolDock* sideDock_ = nullptr;
    QTabWidget* bottomTabs_ = nullptr;
    QTabWidget* sideTabs_ = nullptr;
    bool refreshPending_ = false;
};

}  // namespace je
