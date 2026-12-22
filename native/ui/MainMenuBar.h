#pragma once

#include <QMenuBar>
#include <QPointer>

class QMainWindow;

namespace je {

/// 主選單平常收進標題列左邊的 ☰，不佔一整列；按 ☰、Alt 或選單的快捷鍵時蓋在標題列上展開，用完自動收起。
/// 收起時高度是 0 但仍算可見，所以選單裡的快捷鍵與 Alt 助記符照常運作。也可以在外觀設定裡改回獨立一列。
/// The main menu normally folds into the ☰ at the left of the header instead of taking a row. ☰, Alt or a menu's
/// mnemonic opens it over the header, and it folds away again afterwards. Folded it is zero pixels high yet still
/// visible, so menu shortcuts and Alt mnemonics keep working. The appearance settings can give it its own row back.
class MainMenuBar final : public QMenuBar {
    Q_OBJECT

public:
    explicit MainMenuBar(QMainWindow* window);

    /// 展開時蓋住的標題列 / The header it covers while open.
    void setHeader(QWidget* header) { header_ = header; }
    /// 展開並打開第一個選單 / Open up with the first menu showing.
    void openFirstMenu();
    bool isFolded() const { return !separateRow_ && !isNativeMenuBar(); }

    /// 沒有標題列的畫面（歡迎畫面）沒有 ☰ 可按，所以獨立一列 / A screen without the header, such as the welcome screen, has no ☰
    /// to press, so the menu takes its own row.
    void setHeaderless(bool headerless) { applyRow(headerless || usesSeparateRow()); }

    static bool usesSeparateRow();
    /// 存進設定並套用到每個主視窗 / Save it and apply it to every main window.
    static void setSeparateRow(bool separate);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    int heightForWidth(int width) const override;

signals:
    void foldingChanged(bool folded);

protected:
    bool event(QEvent* event) override;
    void actionEvent(QActionEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void applyRow(bool separate);
    void open();
    void placeOverHeader();
    void foldLater();
    void foldIfIdle();

    QMainWindow* window_;
    QPointer<QWidget> header_;
    /// 展開前有焦點的元件，收起時還給它 / What had the focus before opening; it gets it back on folding.
    QPointer<QWidget> previousFocus_;
    bool separateRow_ = false;
    bool open_ = false;
    bool placing_ = false;
};

}  // namespace je
