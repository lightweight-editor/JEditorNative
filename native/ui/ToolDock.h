#pragma once

#include "ui/Icons.h"

#include <QDockWidget>
#include <QMargins>
#include <QPointer>
#include <QWidget>

#include <functional>

class QLabel;
class QStackedWidget;
class QToolButton;

namespace je {

/// 主視窗的每一塊（編輯區與各個工具視窗）是一座圓角的「島」，島與島之間露出視窗底色。
/// 圓角畫在外框上，內容往內縮幾個像素就不會蓋到，不需要遮罩，捲動維持原本的速度。
/// Every part of the main window, the editor and each tool window, is a rounded island with the window colour
/// showing between them. The corners belong to the frame and the content is inset a few pixels, so no mask is
/// needed and scrolling stays as fast as before.
namespace island {

/// 內容離島邊緣多遠才不會碰到圓角 / How far content stays from the edge to clear the corners.
int inset();
QMargins margins();
void paint(QPainter* painter, const QRectF& rect, const QColor& fill);

}  // namespace island

/// 中央編輯區的島：分頁列用面板色，分頁內容以下用編輯器底色 / The island around the editor: the tab row
/// takes the panel colour and everything from the page down takes the editor background.
class IslandFrame final : public QWidget {
public:
    explicit IslandFrame(QWidget* parent);

    /// 分頁內容的容器；它的上緣就是換底色的地方，沒有分頁時整塊都是面板色
    /// The container of the pages. Its top edge is where the colour changes; with no page the whole island takes the
    /// panel colour.
    void setPages(QStackedWidget* pages);

protected:
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    QPointer<QStackedWidget> pages_;
};

/// 工具視窗：自己的標題列（名稱、選項、收起）與圓角外框 / A tool window with its own title row (name, options and
/// hide) and a rounded frame.
class ToolDock final : public QDockWidget {
    Q_OBJECT

public:
    ToolDock(const QString& title, QWidget* parent);
    QAction* menuAction();
    /// 等共用版面和專案位置都套用後才顯示浮動窗 / Show a floating tool only after both the layout and project position apply.
    void restorePlacement(const std::function<void()>& restore);
    void setVisible(bool visible) override;
    bool isOpen() const { return showWithWindow_ || !isHidden(); }

    /// 在收起鈕左邊加一個按鈕 / Add a button to the left of the hide button.
    QToolButton* addTitleButton(IconId icon, const QString& toolTip);
    QToolButton* optionsButton() const { return options_; }

protected:
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void createTitleBar();
    void updateTitle();
    void updateMetrics();

    QAction* menuAction_ = nullptr;
    QWidget* bar_ = nullptr;
    QLabel* title_ = nullptr;
    QToolButton* options_ = nullptr;
    QToolButton* hide_ = nullptr;
    bool showWithWindow_ = false;
    bool restoring_ = false;
};

}  // namespace je
