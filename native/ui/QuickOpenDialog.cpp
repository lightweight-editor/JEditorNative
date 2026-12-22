#include "ui/QuickOpenDialog.h"
#include "ui/ItemViewKeys.h"

#include "core/FuzzyMatch.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"
#include "ui/WindowChrome.h"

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
#include <QTextLayout>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kDataRole = Qt::UserRole + 1;
constexpr int kDetailRole = Qt::UserRole + 2;
constexpr int kInlineSearchLimit = 1024;
constexpr int kFilterDelayMs = 30;
// 彈窗的大小：視窗的一個比例，但有上限，大螢幕上不會變成一整片 / The popup takes a share of the window, capped so that it
// does not become a wall on a large screen.
constexpr double kWidthRatio = 0.55;
constexpr double kHeightRatio = 0.6;
constexpr int kMaxWidth = 780;
constexpr int kMaxHeight = 560;
constexpr int kTopOffset = 56;
constexpr int kRowHeight = 28;
constexpr int kIconSize = 16;
constexpr int kInputHeight = 40;
constexpr int kEdge = 8;
constexpr int kFooterMargin = 6;

// 共用一個委派繪製所有列，避免每個搜尋結果都建立元件。
// One delegate paints the whole list, avoiding widgets for individual search results.
class ResultDelegate final : public QStyledItemDelegate {
public:
    ResultDelegate(const QLineEdit* input, QObject* parent) : QStyledItemDelegate(parent), input_(input) {}

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
        return {0, scaled(kRowHeight)};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem row(option);
        initStyleOption(&row, index);
        if (!row.widget) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        const QString text = row.text;
        const QIcon icon = row.icon;
        row.text.clear();
        row.icon = {};
        row.features &= ~QStyleOptionViewItem::HasDecoration;
        row.widget->style()->drawControl(QStyle::CE_ItemViewItem, &row, painter, row.widget);
        painter->save();
        painter->setFont(row.font);
        QRect area = row.rect.adjusted(scaled(kEdge), 0, -scaled(kEdge), 0);
        if (!icon.isNull()) {
            const int side = scaled(kIconSize);
            icon.paint(painter, QRect(area.left(), area.center().y() - side / 2, side, side));
            area.setLeft(area.left() + side + scaled(kEdge));
        }
        const bool selected = row.state.testFlag(QStyle::State_Selected);
        const QColor ink = row.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
        const int taken = paintDetail(painter, row, area, index.data(kDetailRole).toString(), ink, selected);
        paintName(painter, row.fontMetrics.elidedText(text, Qt::ElideMiddle, area.width() - taken), area, ink, selected);
        painter->restore();
    }

private:
    /// 靠右的說明；回傳它連同間距佔的寬度 / The detail on the right; returns the width it takes with its gap.
    static int paintDetail(QPainter* painter, const QStyleOptionViewItem& row, const QRect& area, const QString& detail,
                           const QColor& ink, bool selected) {
        if (detail.isEmpty()) {
            return 0;
        }
        const int width = std::min(area.width() / 2, row.fontMetrics.horizontalAdvance(detail) + 1);
        painter->setPen(selected ? ink : row.palette.color(QPalette::PlaceholderText));
        painter->drawText(area, Qt::AlignRight | Qt::AlignVCenter, row.fontMetrics.elidedText(detail, Qt::ElideMiddle, width));
        return width + row.fontMetrics.height();
    }

    /// 名稱，符合輸入的字元用粗體與強調色標出來 / The name, with the characters that match the input bold and accented.
    void paintName(QPainter* painter, const QString& text, const QRect& area, const QColor& ink, bool selected) const {
        QTextLayout layout(text, painter->font());
        QTextOption wrap;
        wrap.setWrapMode(QTextOption::NoWrap);
        layout.setTextOption(wrap);
        QList<QTextLayout::FormatRange> marks;
        QTextCharFormat strong;
        strong.setFontWeight(QFont::Bold);
        if (!selected) {
            strong.setForeground(currentTheme().link);
        }
        for (const int at : fuzzyPositions(input_->text(), text)) {
            if (!marks.isEmpty() && marks.last().start + marks.last().length == at) {
                ++marks.last().length;
            } else {
                marks.append({at, 1, strong});
            }
        }
        layout.setFormats(marks);
        layout.beginLayout();
        QTextLine line = layout.createLine();
        line.setLineWidth(area.width());
        layout.endLayout();
        painter->setPen(ink);
        layout.draw(painter, QPointF(area.left(), area.top() + (area.height() - line.height()) / 2));
    }

    const QLineEdit* input_;
};

QLabel* hint(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setForegroundRole(QPalette::PlaceholderText);
    return label;
}

}  // namespace

QuickOpenDialog::QuickOpenDialog(QWidget* parent, const QString& placeholder)
    : QDialog(parent, Qt::Popup), input_(new QLineEdit(this)), list_(new QListWidget(this)), filterTimer_(new QTimer(this)),
      count_(new QLabel(this)) {
    setAttribute(Qt::WA_DeleteOnClose);
    chrome::roundPopup(this);
    createLayout(placeholder);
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

void QuickOpenDialog::createLayout(const QString& placeholder) {
    auto* layout = new QVBoxLayout(this);
    const int edge = scaled(kEdge);
    layout->setContentsMargins(1, 1, 1, 1);
    layout->setSpacing(0);
    // 輸入欄直接融入彈窗，下面一條細線和結果分開 / The input blends into the popup, with a thin line between it and the results.
    input_->setFrame(false);
    input_->setMinimumHeight(scaled(kInputHeight));
    input_->setClearButtonEnabled(true);
    input_->setPlaceholderText(placeholder);
    input_->addAction(icon(IconId::Search, IconTone::Muted), QLineEdit::LeadingPosition);
    input_->installEventFilter(this);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setItemDelegate(new ResultDelegate(input_, list_));
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setUniformItemSizes(true);
    auto* field = new QHBoxLayout;
    field->setContentsMargins(edge / 2, 0, edge / 2, 0);
    field->addWidget(input_);
    layout->addLayout(field);
    layout->addSpacing(1);
    layout->addWidget(list_, 1);
    layout->addWidget(createFooter());
}

QWidget* QuickOpenDialog::createFooter() {
    auto* footer = new QWidget(this);
    auto* row = new QHBoxLayout(footer);
    const int margin = scaled(kFooterMargin);
    row->setContentsMargins(scaled(kEdge), margin, scaled(kEdge), margin);
    row->setSpacing(2 * scaled(kEdge));
    row->addWidget(hint(QStringLiteral("Enter  ") + tr("Open"), footer));
    splitHint_ = hint(QStringLiteral("Shift+Enter  ") + tr("Split Right"), footer);
    row->addWidget(splitHint_);
    row->addWidget(hint(QStringLiteral("Esc  ") + tr("Close"), footer));
    row->addStretch();
    count_->setForegroundRole(QPalette::PlaceholderText);
    row->addWidget(count_);
    return footer;
}

void QuickOpenDialog::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    const Theme& theme = currentTheme();
    painter.fillRect(rect(), theme.windowBackground);
    painter.fillRect(QRect(0, input_->y(), width(), input_->height()), theme.panelBackground);
    painter.fillRect(QRect(0, list_->y() - 1, width(), 1), theme.border);
    painter.setPen(theme.border);
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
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
        tabs_->setExpanding(false);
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
        const int width = std::min(static_cast<int>(area.width() * kWidthRatio), scaled(kMaxWidth));
        const int height = std::min(static_cast<int>(area.height() * kHeightRatio), scaled(kMaxHeight));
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
        if (item.file) {
            row->setIcon(fileIcon(item.text));
        } else if (item.icon) {
            row->setIcon(icon(*item.icon, IconTone::Muted));
        }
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
