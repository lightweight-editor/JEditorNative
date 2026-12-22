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
    open();
    setFocus(Qt::ShortcutFocusReason);
    for (QAction* action : actions()) {
        if (action->isVisible() && action->isEnabled() && action->menu() != nullptr) {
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
    placeOverHeader();
}

void MainMenuBar::placeOverHeader() {
    const QScopedValueRollback guard(placing_, true);
    const bool covers = header_ != nullptr && header_->isVisibleTo(window_);
    setProperty(AdaptiveStyle::kMenuBarMargin, 0);
    const int natural = QMenuBar::sizeHint().height();
    const int height = covers ? std::max(natural, header_->height()) : natural;
    // 項目在標題列裡垂直置中 / The items sit in the vertical middle of the header.
    setProperty(AdaptiveStyle::kMenuBarMargin, (height - natural) / 2);
    setGeometry(0, covers ? header_->y() : 0, window_->width(), height);
    raise();
}

void MainMenuBar::resizeEvent(QResizeEvent* event) {
    QMenuBar::resizeEvent(event);
    // 展開期間主視窗重新排版會把高度設回 0 / A relayout of the main window while open sets the height back to 0.
    if (open_ && !placing_ && height() == 0) {
        placeOverHeader();
    }
}

bool MainMenuBar::event(QEvent* event) {
    // 先展開再處理助記符，彈出選單才會出現在項目下方 / Open before the mnemonic is handled, so the menu drops from its item.
    if (event->type() == QEvent::Shortcut) {
        open();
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
