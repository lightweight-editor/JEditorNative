#include "ui/QuickOpenDialog.h"
#include "ui/ItemViewKeys.h"

#include "core/FuzzyMatch.h"
#include "ui/UiMetrics.h"

#include <QFutureWatcher>
#include <QLabel>
#include <QtConcurrentRun>
#include <QPainter>
#include <QStyle>
#include <QStyledItemDelegate>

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

constexpr int kDataRole = Qt::UserRole + 1;
constexpr int kInlineSearchLimit = 1024;
constexpr int kFilterDelayMs = 30;
constexpr double kWidthRatio = 0.55;
constexpr double kHeightRatio = 0.6;
constexpr int kTopOffset = 60;
constexpr int kDetailRole = Qt::UserRole + 2;

// 共用一個委派繪製所有列，避免每個搜尋結果都建立元件。
// One delegate paints the whole list, avoiding widgets for individual search results.
class ResultDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
        return {0, option.fontMetrics.height() * 2};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem row(option);
        initStyleOption(&row, index);
        const bool selected = row.state.testFlag(QStyle::State_Selected);
        const QString text = row.text;
        row.text.clear();
        if (!row.widget) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        row.widget->style()->drawControl(QStyle::CE_ItemViewItem, &row, painter, row.widget);
        const QString detail = index.data(kDetailRole).toString();
        const int gap = row.fontMetrics.height();
        const QRect area = row.rect.adjusted(gap / 2, 0, -gap / 2, 0);
        const int width = detail.isEmpty() ? 0
            : std::min(area.width() / 2, row.fontMetrics.horizontalAdvance(detail));
        painter->save();
        painter->setFont(row.font);
        painter->setPen(row.palette.color(selected ? QPalette::HighlightedText : QPalette::Text));
        const int available = detail.isEmpty() ? area.width() : area.width() - width - gap;
        painter->drawText(area, Qt::AlignLeft | Qt::AlignVCenter,
                          row.fontMetrics.elidedText(text, Qt::ElideMiddle, available));
        if (!detail.isEmpty()) {
            painter->setPen(row.palette.color(selected ? QPalette::HighlightedText : QPalette::PlaceholderText));
            painter->drawText(area, Qt::AlignRight | Qt::AlignVCenter,
                              row.fontMetrics.elidedText(detail, Qt::ElideMiddle, width));
        }
        painter->restore();
    }
};

}  // namespace

QuickOpenDialog::QuickOpenDialog(QWidget* parent, const QString& placeholder)
    : QDialog(parent, Qt::Popup), input_(new QLineEdit(this)), list_(new QListWidget(this)), filterTimer_(new QTimer(this)),
      count_(new QLabel(this)) {
    setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(this);
    const int margin = scaled(10);
    layout->setContentsMargins(margin, margin, margin, margin);
    input_->setMinimumHeight(scaled(36));
    input_->setClearButtonEnabled(true);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setItemDelegate(new ResultDelegate(list_));
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(input_);
    layout->addWidget(list_);
    auto* footer = new QHBoxLayout;
    footer->addWidget(new QLabel(QStringLiteral("↑ ↓     Enter   ") + tr("Open") + QStringLiteral("     Esc   ") + tr("Close"), this));
    splitHint_ = new QLabel(QStringLiteral("   Shift+Enter   ") + tr("Split Right"), this);
    footer->addWidget(splitHint_);
    footer->addStretch();
    footer->addWidget(count_);
    layout->addLayout(footer);
    input_->setPlaceholderText(placeholder);
    input_->installEventFilter(this);
    list_->setUniformItemSizes(true);
    filterTimer_->setSingleShot(true);
    filterTimer_->setInterval(kFilterDelayMs);
    connect(filterTimer_, &QTimer::timeout, this, &QuickOpenDialog::applyFilter);
    connect(input_, &QLineEdit::textChanged, this, [this] {
        ++queryRevision_;
        querySource_.reset();
        acceptWhenReady_ = false;
        alternate_ = false;
        invalidateResults();
        filterTimer_->start();
    });
    activateOnReturn(list_);
    connect(list_, &QListWidget::itemActivated, this, &QuickOpenDialog::accept);
}

QuickOpenDialog::~QuickOpenDialog() {
    if (cancel_) {
        cancel_->store(true);
    }
}

void QuickOpenDialog::setSource(QuickSource source) {
    source_ = std::move(source);
    if (!querySource_ && !filterTimer_->isActive()) {
        invalidateResults();
        applyFilter();
    }
}

void QuickOpenDialog::setQuerySource(quint64 revision, QuickSource source) {
    if (queryRevision_ != revision) {
        return;
    }
    querySource_ = std::move(source);
    invalidateResults();
    if (!filterTimer_->isActive()) {
        applyFilter();
    }
}

void QuickOpenDialog::setItems(QList<QuickItem> items) {
    setSource(QuickSource::fromItems(items));
}

QuickSource QuickSource::fromItems(const QList<QuickItem>& items) {
    const bool files = std::any_of(items.cbegin(), items.cend(), [](const QuickItem& item) { return item.file; });
    return {static_cast<int>(items.size()), files,
            [items](int i, bool filesOnly) -> std::optional<QString> {
                const auto& item = items.at(i);
                if (filesOnly && !item.file) {
                    return std::nullopt;
                }
                return item.file ? item.detail : item.text;
            },
            [items](int i) { return items.at(i); }};
}

void QuickOpenDialog::setTabs(const QStringList& names) {
    if (tabs_ == nullptr) {
        tabs_ = new QTabBar(this);
        tabs_->setDrawBase(false);
        static_cast<QVBoxLayout*>(layout())->insertWidget(0, tabs_);
        connect(tabs_, &QTabBar::currentChanged, this, [this](int index) {
            alternate_ = false;
            acceptWhenReady_ = false;
            emit tabChanged(index);
        });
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

void QuickOpenDialog::popup() {
    if (QWidget* owner = parentWidget()) {
        const QRect area = owner->window()->geometry();
        const int width = static_cast<int>(area.width() * kWidthRatio);
        const int height = static_cast<int>(area.height() * kHeightRatio);
        setGeometry(area.x() + (area.width() - width) / 2, area.y() + scaled(kTopOffset), width, height);
    }
    splitHint_->setVisible(isSignalConnected(QMetaMethod::fromSignal(&QuickOpenDialog::chosenAlternate)));
    if (currentSource().hasFiles) {
        input_->setPlaceholderText(input_->placeholderText() + QStringLiteral("    src/main.py:12:3"));
    }
    show();
    input_->setFocus();
}

void QuickOpenDialog::invalidateResults() {
    if (cancel_) {
        cancel_->store(true);
        cancel_.reset();
    }
    list_->clear();
    count_->setText(QStringLiteral("…"));
}

void QuickOpenDialog::done(int result) {
    filterTimer_->stop();
    ++queryRevision_;
    acceptWhenReady_ = false;
    invalidateResults();
    QDialog::done(result);
}

void QuickOpenDialog::applyFilter() {
    const auto filter = currentSource().hasFiles ? parseFileQuery(query()) : FileQuery{query(), std::nullopt};
    const auto rank = [key = currentSource().keyAt, size = currentSource().count, filter](const std::atomic_bool* cancel) {
        return fuzzyRank(filter.pattern, size, [&](int i) { return key(i, filter.position.has_value()); },
                         kVisibleLimit, cancel);
    };
    if (currentSource().count <= kInlineSearchLimit) {
        showResults(rank(nullptr));
    } else {
        const auto cancel = std::make_shared<std::atomic_bool>(false);
        cancel_ = cancel;
        auto* watcher = new QFutureWatcher<QList<int>>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel] {
            watcher->deleteLater();
            if (cancel_ == cancel) {
                cancel_.reset();
                showResults(watcher->result());
            }
        });
        watcher->setFuture(QtConcurrent::run([rank, cancel] { return rank(cancel.get()); }));
    }
    if (issuedRevision_ != queryRevision_) {
        issuedRevision_ = queryRevision_;
        emit queryChanged(query());
    }
}

void QuickOpenDialog::showResults(const QList<int>& indices) {
    QList<int> ordered = indices;
    if (keepOrder_) {
        std::sort(ordered.begin(), ordered.end());
    }
    for (const int index : std::as_const(ordered)) {
        const QuickItem item = currentSource().itemAt(index);
        auto* row = new QListWidgetItem(item.text, list_);
        row->setData(kDetailRole, item.detail);
        row->setData(Qt::AccessibleDescriptionRole, item.detail);
        row->setData(kDataRole, item.data);
    }
    count_->setText(QStringLiteral("%1 / %2").arg(list_->count()).arg(currentSource().count));
    if (list_->count() > 0) {
        list_->setCurrentRow(0);
    }
    if (acceptWhenReady_) {
        acceptWhenReady_ = false;
        accept();
    }
}

void QuickOpenDialog::accept() {
    QListWidgetItem* current = list_->currentItem();
    if (current == nullptr) {
        alternate_ = false;
        return;
    }
    const QVariant chosenData = current->data(kDataRole);
    if (!chosenData.isValid() || enterGroup(chosenData)) {
        alternate_ = false;
        return;
    }
    QDialog::accept();
    if (alternate_ && isSignalConnected(QMetaMethod::fromSignal(&QuickOpenDialog::chosenAlternate))) {
        emit chosenAlternate(chosenData);
    } else {
        emit chosen(chosenData);
    }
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
                if (cancel_) {
                    acceptWhenReady_ = true;
                } else {
                    accept();
                }
                return true;
            default:
                break;
        }
    }
    return QDialog::eventFilter(watched, event);
}

}  // namespace je
