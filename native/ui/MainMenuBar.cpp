#include "ui/MainMenuBar.h"

#include "core/Settings.h"
#include "ui/AdaptiveStyle.h"

#include <QActionEvent>
#include <QApplication>
#include <QKeyEvent>
#include <QLayout>
#include <QMainWindow>
#include <QMenu>
#include <QScopedValueRollback>
#include <QTimer>

#include <algorithm>

namespace je {

MainMenuBar::MainMenuBar(QMainWindow* window) : QMenuBar(window), window_(window), separateRow_(usesSeparateRow()) {
    setObjectName(QStringLiteral("MainMenu"));
}

bool MainMenuBar::usesSeparateRow() {
    return openSettings()->value(settings_keys::kMenuBarRow, false).toBool();
}

void MainMenuBar::setSeparateRow(bool separate) {
    openSettings()->setValue(settings_keys::kMenuBarRow, separate);
    for (QWidget* window : QApplication::topLevelWidgets()) {
        if (auto* bar = window->findChild<MainMenuBar*>(QString(), Qt::FindDirectChildrenOnly)) {
            bar->applyRow(separate);
        }
    }
}

void MainMenuBar::applyRow(bool separate) {
    if (separate == separateRow_) {
        return;
    }
    separateRow_ = separate;
    open_ = false;
    setProperty(AdaptiveStyle::kMenuBarMargin, QVariant());
    updateGeometry();
    window_->layout()->invalidate();
    window_->layout()->activate();
    emit foldingChanged(isFolded());
}

QSize MainMenuBar::sizeHint() const {
    return isFolded() ? QSize(0, 0) : QMenuBar::sizeHint();
}

QSize MainMenuBar::minimumSizeHint() const {
    return isFolded() ? QSize(0, 0) : QMenuBar::minimumSizeHint();
}

int MainMenuBar::heightForWidth(int width) const {
    return isFolded() ? 0 : QMenuBar::heightForWidth(width);
}

void MainMenuBar::openFirstMenu() {
    openMenu([](const QAction*) { return true; });
}

void MainMenuBar::openMenu(const std::function<bool(const QAction*)>& wanted) {
    open();
    setFocus(Qt::ShortcutFocusReason);
    for (QAction* action : actions()) {
        if (action->isVisible() && action->isEnabled() && action->menu() != nullptr && wanted(action)) {
            setActiveAction(action);
            return;
        }
    }
}

void MainMenuBar::open() {
    if (!isFolded() || open_) {
        return;
    }
    open_ = true;
    if (QWidget* focus = QApplication::focusWidget(); focus != this) {
        previousFocus_ = focus;
    }
    setProperty(AdaptiveStyle::kMenuBarMargin, 0);
    naturalHeight_ = QMenuBar::sizeHint().height();
    placeOverHeader();
    raise();
}

int MainMenuBar::openWidth() const {
    const bool limited = uncovered_ != nullptr && uncovered_->isVisibleTo(window_);
    return limited ? uncovered_->mapTo(window_, QPoint()).x() : window_->width();
}

void MainMenuBar::placeOverHeader() {
    const QScopedValueRollback guard(placing_, true);
    const bool covers = header_ != nullptr && header_->isVisibleTo(window_);
    const int height = covers ? std::max(naturalHeight_, header_->height()) : naturalHeight_;
    // 項目在標題列裡垂直置中 / The items sit in the vertical middle of the header.
    setProperty(AdaptiveStyle::kMenuBarMargin, (height - naturalHeight_) / 2);
    setGeometry(0, covers ? header_->y() : 0, covers ? openWidth() : window_->width(), height);
}

void MainMenuBar::resizeEvent(QResizeEvent* event) {
    // 展開期間主視窗重新排版會把高度設回 0 / A relayout of the main window while open sets the height back to 0.
    if (open_ && !placing_ && height() == 0) {
        placeOverHeader();
        return;
    }
    // QMenuBar 每次改變大小都要求主視窗再排版一次。放回原本的大小時不能告訴它，否則兩邊互相觸發，選單開著就不停重排、
    // 重畫；它每次重排也會忘記打開的是哪個選單，滑鼠一動就把選單關掉重開，看起來像字在抖動
    // QMenuBar asks the main window for another layout whenever its size changes. It must not hear about getting its old
    // size back, or the two keep triggering each other without end while a menu is open. Each layout also makes it forget
    // which menu is open, so every mouse move closed the menu and opened it again, which looked like jittering text.
    if (open_ && event->size() == laidOut_) {
        return;
    }
    laidOut_ = event->size();
    QMenuBar::resizeEvent(event);
}

bool MainMenuBar::event(QEvent* event) {
    // 要先展開，彈出選單才會出現在項目下方。但是展開時 QMenuBar 會重新登記助記符，這個事件的編號就對不上了，所以改用按鍵找選單
    // The bar opens first, so the menu drops from its item. Opening makes QMenuBar register its mnemonics anew, though, and
    // this event's id no longer matches one, so the menu is found by its key.
    if (event->type() == QEvent::Shortcut && isFolded() && !open_) {
        openMenu([key = static_cast<QShortcutEvent*>(event)->key()](const QAction* action) {
            return QKeySequence::mnemonic(action->text()) == key;
        });
        return true;
    }
    return QMenuBar::event(event);
}

void MainMenuBar::actionEvent(QActionEvent* event) {
    QMenuBar::actionEvent(event);
    if (event->type() == QEvent::ActionAdded && event->action()->menu() != nullptr) {
        connect(event->action()->menu(), &QMenu::aboutToHide, this, &MainMenuBar::foldLater, Qt::UniqueConnection);
    }
}

void MainMenuBar::focusInEvent(QFocusEvent* event) {
    open();
    QMenuBar::focusInEvent(event);
}

void MainMenuBar::focusOutEvent(QFocusEvent* event) {
    QMenuBar::focusOutEvent(event);
    foldLater();
}

void MainMenuBar::keyPressEvent(QKeyEvent* event) {
    QMenuBar::keyPressEvent(event);
    foldLater();
}

void MainMenuBar::foldLater() {
    // 在選單之間移動時會先關一個再開下一個，等這一輪結束再決定 / Moving between menus closes one before opening the next, so
    // the decision waits for the end of this turn.
    if (open_) {
        QTimer::singleShot(0, this, &MainMenuBar::foldIfIdle);
    }
}

void MainMenuBar::foldIfIdle() {
    if (!open_ || (hasFocus() && activeAction() != nullptr) || QApplication::activePopupWidget() != nullptr) {
        return;
    }
    open_ = false;
    if (hasFocus() && previousFocus_ != nullptr) {
        previousFocus_->setFocus(Qt::MenuBarFocusReason);
    }
    setGeometry(0, 0, window_->width(), 0);
}

}  // namespace je
