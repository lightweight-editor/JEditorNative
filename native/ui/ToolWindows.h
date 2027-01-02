#pragma once

#include "core/ToolWindowLayout.h"
#include "ui/Icons.h"

#include <QList>
#include <QObject>
#include <QPointer>
#include <QToolButton>

#include <functional>
#include <optional>

class QAction;
class QDockWidget;
class QMainWindow;
class QMenu;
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

/// 每個工具各有停駐窗，圖示列和選單都按工具識別碼找到它。
/// Each tool has its own dock. The stripes and menus address it by tool id.
class ToolWindows final : public QObject {
    Q_OBJECT

public:
    explicit ToolWindows(QMainWindow* window);

    /// 還原預設版面時，Qt 的快照不包含稍後才建立的停駐窗。
    /// The default Qt layout snapshot excludes docks created on first use.
    void captureDefaults();
    void resetLateDocks();

    QToolBar* leftStripe() const { return left_; }

    void addDock(const QString& id, QDockWidget* dock);
    void addPanel(const QString& id, QWidget* panel, const QString& title, const std::function<void()>& place = {});
    /// 開啟它的選單動作：還沒建立的工具視窗靠它第一次打開，提示也顯示它的快捷鍵
    /// The menu action that opens it. A tool window not yet created opens through it, and the tooltip shows its shortcut.
    void link(const QString& id, QAction* action, const QString& title = {});

    /// 移到編輯器分頁後仍屬於原工具，但 homeOf 會回傳 nullptr。
    /// A panel in an editor tab keeps its identity, but homeOf returns nullptr until it returns.
    bool owns(const QWidget* panel) const;
    QDockWidget* homeOf(const QWidget* panel) const;
    bool reveal(QWidget* panel);
    bool isShowing(const QWidget* panel) const;
    void conceal(const QWidget* panel);
    void takeBack(QWidget* panel);
    QWidget* currentPanel() const;
    void hideActive();
    void setBadge(const QString& id, std::optional<IconTone> badge);

signals:
    void dockAdded(QDockWidget* dock);
    void editorTabRequested(QWidget* panel);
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
        bool inDefaultLayout = false;
    };

    void createStripes();
    void placeDock(QDockWidget* dock, ToolSide side);
    Tool& toolFor(const QString& id);
    const Tool* toolOf(const QWidget* panel) const;
    StripeButton* makeButton(const QString& id);
    void placeButton(Tool& tool);
    void toggle(const QString& id);
    bool inFront(const QDockWidget* dock) const;
    void watch(QDockWidget* dock);
    void refreshLater();
    void refresh();
    void moveTo(const QString& id, ToolSide side);
    void setPinned(const QString& id, bool pinned);
    void saveLayout() const;
    void showButtonMenu(const QString& id, const QPoint& where);
    void addMoveAction(QMenu& menu, const QString& id);
    void showOptions(ToolDock* dock);
    void fillMoreMenu();

    QMainWindow* window_;
    ToolWindowLayout layout_;
    QList<Tool> tools_;
    QToolBar* left_ = nullptr;
    QToolBar* right_ = nullptr;
    QToolButton* more_ = nullptr;
    QMenu* moreMenu_ = nullptr;
    QAction* moreSlot_ = nullptr;
    QPointer<QWidget> recentPanel_;
    bool refreshPending_ = false;
};

}  // namespace je
