#include "ui/TabPageRow.h"

#include <QEvent>
#include <QStackedWidget>
#include <QTabWidget>

namespace je {

TabPageRow::TabPageRow(QWidget* row) : QObject(row), row_(row) {
    row_->installEventFilter(this);
}

void TabPageRow::moveTo(QTabWidget* tabs) {
    if (tabs == tabs_) {
        return;
    }
    if (pages_ != nullptr) {
        pages_->removeEventFilter(this);
        pages_->setGeometry(given_);
    }
    const bool shown = !row_->isHidden();
    tabs_ = tabs;
    pages_ = tabs != nullptr ? tabs->findChild<QStackedWidget*>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
    if (pages_ == nullptr) {
        return;
    }
    row_->setParent(tabs);
    given_ = pages_->geometry();
    placed_ = given_;
    pages_->installEventFilter(this);
    row_->setVisible(shown);
    place();
}

bool TabPageRow::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    if (watched == pages_ && (type == QEvent::Move || type == QEvent::Resize)) {
        // 位置和我們排的不同，就是 QTabWidget 重新排版了 / A position other than ours means QTabWidget laid itself out again.
        if (pages_->geometry() != placed_) {
            given_ = pages_->geometry();
            place();
        }
    } else if (watched == row_ && (type == QEvent::ShowToParent || type == QEvent::HideToParent || type == QEvent::LayoutRequest)) {
        place();
    }
    return QObject::eventFilter(watched, event);
}

void TabPageRow::place() {
    if (pages_ == nullptr) {
        return;
    }
    placed_ = given_;
    if (!row_->isHidden()) {
        const int height = qMin(row_->sizeHint().height(), given_.height());
        row_->setGeometry(given_.x(), given_.y(), given_.width(), height);
        placed_.setTop(given_.top() + height);
        row_->raise();
    }
    pages_->setGeometry(placed_);
}

}  // namespace je
