#include "ui/QuickOpenDialog.h"

#include "core/FuzzyMatch.h"

#include <QKeyEvent>
#include <QMetaMethod>
#include <QLineEdit>
#include <QListWidget>
#include <QTabBar>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kIndexRole = Qt::UserRole + 1;
constexpr int kFilterDelayMs = 30;
constexpr double kWidthRatio = 0.55;
constexpr double kHeightRatio = 0.6;
constexpr int kTopOffset = 60;

}  // namespace

QuickOpenDialog::QuickOpenDialog(QWidget* parent, const QString& placeholder)
    : QDialog(parent, Qt::Popup), input_(new QLineEdit(this)), list_(new QListWidget(this)), filterTimer_(new QTimer(this)) {
    setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->addWidget(input_);
    layout->addWidget(list_);
    input_->setPlaceholderText(placeholder);
    input_->installEventFilter(this);
    list_->setUniformItemSizes(true);
    filterTimer_->setSingleShot(true);
    filterTimer_->setInterval(kFilterDelayMs);
    connect(filterTimer_, &QTimer::timeout, this, &QuickOpenDialog::applyFilter);
    connect(input_, &QLineEdit::textChanged, filterTimer_, qOverload<>(&QTimer::start));
    connect(list_, &QListWidget::itemActivated, this, &QuickOpenDialog::accept);
}

void QuickOpenDialog::setItems(QList<QuickItem> items) {
    items_ = std::move(items);
    texts_.clear();
    texts_.reserve(items_.size());
    for (const QuickItem& item : items_) {
        texts_.append(item.text);
    }
    applyFilter();
}

void QuickOpenDialog::setTabs(const QStringList& names) {
    if (tabs_ == nullptr) {
        tabs_ = new QTabBar(this);
        tabs_->setDrawBase(false);
        static_cast<QVBoxLayout*>(layout())->insertWidget(0, tabs_);
        connect(tabs_, &QTabBar::currentChanged, this, &QuickOpenDialog::tabChanged);
    }
    while (tabs_->count() > 0) {
        tabs_->removeTab(0);
    }
    for (const QString& name : names) {
        tabs_->addTab(name);
    }
}

int QuickOpenDialog::currentTab() const {
    return tabs_ != nullptr ? tabs_->currentIndex() : 0;
}

QString QuickOpenDialog::query() const {
    return input_->text();
}

void QuickOpenDialog::replaceItems(QList<QuickItem> items) {
    setItems(std::move(items));
}

void QuickOpenDialog::popup() {
    if (QWidget* owner = parentWidget()) {
        const QRect area = owner->window()->geometry();
        const int width = static_cast<int>(area.width() * kWidthRatio);
        const int height = static_cast<int>(area.height() * kHeightRatio);
        setGeometry(area.x() + (area.width() - width) / 2, area.y() + kTopOffset, width, height);
    }
    show();
    input_->setFocus();
}

void QuickOpenDialog::applyFilter() {
    list_->clear();
    QList<int> indices = fuzzyRank(input_->text(), texts_, kVisibleLimit);
    if (keepOrder_) {
        std::sort(indices.begin(), indices.end());
    }
    for (const int index : indices) {
        const QuickItem& item = items_[index];
        const QString shown = item.detail.isEmpty() ? item.text : QStringLiteral("%1    %2").arg(item.text, item.detail);
        auto* row = new QListWidgetItem(shown, list_);
        row->setData(kIndexRole, index);
    }
    if (list_->count() > 0) {
        list_->setCurrentRow(0);
    }
    if (input_->text() != lastQuery_) {
        lastQuery_ = input_->text();
        emit queryChanged(lastQuery_);
    }
}

void QuickOpenDialog::accept() {
    QListWidgetItem* current = list_->currentItem();
    if (current != nullptr) {
        const QVariant chosenData = items_[current->data(kIndexRole).toInt()].data;
        QDialog::accept();
        if (alternate_ && isSignalConnected(QMetaMethod::fromSignal(&QuickOpenDialog::chosenAlternate))) {
            emit chosenAlternate(chosenData);
        } else {
            emit chosen(chosenData);
        }
        return;
    }
    QDialog::reject();
}

bool QuickOpenDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == input_ && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        const int row = list_->currentRow();
        switch (key->key()) {
            case Qt::Key_Down:
                list_->setCurrentRow(std::min(row + 1, list_->count() - 1));
                return true;
            case Qt::Key_Up:
                list_->setCurrentRow(std::max(row - 1, 0));
                return true;
            case Qt::Key_Tab:
            case Qt::Key_Backtab:
                // 有分頁時 Tab 換分頁 / With tabs, Tab moves between them.
                if (tabs_ != nullptr && tabs_->count() > 1) {
                    const int step = key->key() == Qt::Key_Tab ? 1 : tabs_->count() - 1;
                    tabs_->setCurrentIndex((tabs_->currentIndex() + step) % tabs_->count());
                    return true;
                }
                break;
            case Qt::Key_PageDown:
            case Qt::Key_PageUp:
                QCoreApplication::sendEvent(list_, event);
                return true;
            case Qt::Key_Return:
            case Qt::Key_Enter:
                // 還沒篩選完就按 Enter：先篩選，選到的才是眼前打的字
                // Enter before the filter has run: filter first, so the pick matches what was typed.
                if (filterTimer_->isActive()) {
                    filterTimer_->stop();
                    applyFilter();
                }
                // Shift+Enter 在旁邊的分割群組開（PyCharm 的 Open in Right Split）
                // Shift+Enter opens in the split group beside (PyCharm's Open in Right Split).
                alternate_ = key->modifiers().testFlag(Qt::ShiftModifier);
                accept();
                return true;
            default:
                break;
        }
    }
    return QDialog::eventFilter(watched, event);
}

}  // namespace je
