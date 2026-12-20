#include "ui/RunAnythingPopup.h"

#include "ui/ItemViewKeys.h"
#include "ui/UiMetrics.h"

#include <QApplication>
#include <QDir>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QStyle>
#include <QStyleHints>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kDetailRole = Qt::UserRole + 1;
constexpr int kMargin = 10;
constexpr int kInputHeight = 36;
constexpr int kRowPadding = 8;
constexpr int kTopOffset = 60;
constexpr double kWidthRatio = 0.55;
constexpr double kHeightRatio = 0.5;
constexpr double kFolderRatio = 0.6;

// 一個委派畫所有列：左邊是指令，右邊灰字是種類 / One delegate paints every row: the command on the left, its kind in grey on the right.
class SuggestionDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex&) const override {
        return {0, option.fontMetrics.height() + scaled(kRowPadding)};
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem row(option);
        initStyleOption(&row, index);
        if (row.widget == nullptr) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        const QString text = row.text;
        row.text.clear();
        row.widget->style()->drawControl(QStyle::CE_ItemViewItem, &row, painter, row.widget);
        const bool selected = row.state.testFlag(QStyle::State_Selected);
        const QString detail = index.data(kDetailRole).toString();
        const int gap = row.fontMetrics.height();
        const QRect area = row.rect.adjusted(gap / 2, 0, -gap / 2, 0);
        const int detailWidth = detail.isEmpty() ? 0 : std::min(area.width() / 2, row.fontMetrics.horizontalAdvance(detail));
        painter->save();
        painter->setFont(row.font);
        painter->setPen(row.palette.color(selected ? QPalette::HighlightedText : QPalette::Text));
        const int available = detail.isEmpty() ? area.width() : area.width() - detailWidth - gap;
        painter->drawText(area, Qt::AlignLeft | Qt::AlignVCenter, row.fontMetrics.elidedText(text, Qt::ElideMiddle, available));
        if (!detail.isEmpty()) {
            painter->setPen(row.palette.color(selected ? QPalette::HighlightedText : QPalette::PlaceholderText));
            painter->drawText(area, Qt::AlignRight | Qt::AlignVCenter, row.fontMetrics.elidedText(detail, Qt::ElideRight, detailWidth));
        }
        painter->restore();
    }
};

}  // namespace

RunAnythingPopup::RunAnythingPopup(QWidget* parent, RunAnythingInputs inputs, const QString& folder)
    : QDialog(parent, Qt::Popup), input_(new QLineEdit(this)), list_(new QListWidget(this)), folder_(new QLabel(this)),
      folderPath_(folder), inputs_(std::move(inputs)) {
    setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(this);
    const int margin = scaled(kMargin);
    layout->setContentsMargins(margin, margin, margin, margin);
    input_->setMinimumHeight(scaled(kInputHeight));
    input_->setClearButtonEnabled(true);
    input_->setPlaceholderText(tr("Run Anything: a configuration, a Python file, pytest, pip install, npm run or any command"));
    input_->installEventFilter(this);
    list_->setFrameShape(QFrame::NoFrame);
    list_->setUniformItemSizes(true);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setItemDelegate(new SuggestionDelegate(list_));
    layout->addWidget(input_);
    layout->addWidget(list_);
    // 提示列：指令在哪個資料夾跑，以及 Shift+Enter 除錯 / The hint row: where commands run, and Shift+Enter to debug.
    auto* hints = new QHBoxLayout;
    folder_->setForegroundRole(QPalette::PlaceholderText);
    folder_->setToolTip(QDir::toNativeSeparators(folderPath_));
    hints->addWidget(folder_);
    hints->addStretch();
    auto* keys = new QLabel(QStringLiteral("Shift+Enter  ") + tr("Debug") + QStringLiteral("     Tab  ") + tr("Complete"), this);
    keys->setForegroundRole(QPalette::PlaceholderText);
    hints->addWidget(keys);
    layout->addLayout(hints);
    activateOnReturn(list_);
    connect(list_, &QListWidget::itemActivated, this,
            [this] { choose(QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)); });
    connect(input_, &QLineEdit::textChanged, this, &RunAnythingPopup::refresh);
    refresh();
}

void RunAnythingPopup::setNpmScripts(const QStringList& scripts) {
    inputs_.npmScripts = scripts;
    refresh();
}

QString RunAnythingPopup::query() const {
    return input_->text();
}

void RunAnythingPopup::popup() {
    if (QWidget* owner = parentWidget()) {
        const QRect area = owner->window()->geometry();
        const int width = static_cast<int>(area.width() * kWidthRatio);
        const int height = static_cast<int>(area.height() * kHeightRatio);
        setGeometry(area.x() + (area.width() - width) / 2, area.y() + scaled(kTopOffset), width, height);
    }
    const QString folder = tr("Runs in %1").arg(QDir::toNativeSeparators(folderPath_));
    folder_->setText(folder_->fontMetrics().elidedText(folder, Qt::ElideMiddle, static_cast<int>(width() * kFolderRatio)));
    show();
    input_->setFocus();
}

QString RunAnythingPopup::detailFor(const RunAnythingSuggestion& suggestion) const {
    switch (suggestion.kind) {
    case RunAnythingSuggestion::Kind::Configuration:
        return suggestion.detail;
    case RunAnythingSuggestion::Kind::Recent:
        return tr("Recent");
    case RunAnythingSuggestion::Kind::Template:
        return tr("Complete");
    case RunAnythingSuggestion::Kind::Command:
        return tr("Run command");
    case RunAnythingSuggestion::Kind::File:
    case RunAnythingSuggestion::Kind::Module:
    case RunAnythingSuggestion::Kind::Test:
    case RunAnythingSuggestion::Kind::NpmScript:
        break;
    }
    return {};
}

void RunAnythingPopup::refresh() {
    // 補完只看記憶體裡的清單，每次按鍵直接重算 / Suggestions come from in-memory lists, so each keystroke recomputes them.
    suggestions_ = runAnythingSuggestions(input_->text(), inputs_);
    list_->clear();
    for (const RunAnythingSuggestion& suggestion : std::as_const(suggestions_)) {
        auto* row = new QListWidgetItem(suggestion.text, list_);
        const QString detail = detailFor(suggestion);
        row->setData(kDetailRole, detail);
        row->setData(Qt::AccessibleDescriptionRole, detail);
    }
    if (list_->count() > 0) {
        list_->setCurrentRow(0);
    }
}

void RunAnythingPopup::choose(bool debug) {
    const int row = list_->currentRow();
    if (row < 0 || row >= suggestions_.size()) {
        const QString typed = input_->text().trimmed();
        if (!typed.isEmpty()) {
            accept();
            emit executeRequested(typed, false, debug);
        }
        return;
    }
    const RunAnythingSuggestion suggestion = suggestions_.at(row);
    // 範本還缺參數：補進輸入框，不執行 / A template still lacks its argument: fill the input instead of running.
    if (suggestion.kind == RunAnythingSuggestion::Kind::Template) {
        input_->setText(suggestion.text);
        input_->setFocus();
        return;
    }
    accept();
    emit executeRequested(suggestion.text, suggestion.kind == RunAnythingSuggestion::Kind::Configuration, debug);
}

void RunAnythingPopup::complete() {
    const int row = list_->currentRow();
    if (row < 0 || row >= suggestions_.size() || suggestions_.at(row).kind == RunAnythingSuggestion::Kind::Configuration) {
        return;
    }
    input_->setText(suggestions_.at(row).text);
}

bool RunAnythingPopup::eventFilter(QObject* watched, QEvent* event) {
    if (watched != input_ || event->type() != QEvent::KeyPress) {
        return QDialog::eventFilter(watched, event);
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    const int row = list_->currentRow();
    switch (key->key()) {
    case Qt::Key_Down:
        list_->setCurrentRow(std::min(row + 1, list_->count() - 1));
        return true;
    case Qt::Key_Up:
        list_->setCurrentRow(std::max(row - 1, 0));
        return true;
    case Qt::Key_PageDown:
    case Qt::Key_PageUp:
        QCoreApplication::sendEvent(list_, event);
        return true;
    case Qt::Key_Tab:
        complete();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        choose(key->modifiers().testFlag(Qt::ShiftModifier));
        return true;
    default:
        break;
    }
    return QDialog::eventFilter(watched, event);
}

DoubleCtrlFilter::DoubleCtrlFilter(QWidget* window)
    : QObject(window), window_(window), detector_(QGuiApplication::styleHints()->mouseDoubleClickInterval()) {
    // 間隔跟系統的連按兩下滑鼠一致，和 PyCharm 相同 / The interval is the platform double-click interval, as in PyCharm.
    qApp->installEventFilter(this);
}

DoubleCtrlFilter::~DoubleCtrlFilter() {
    qApp->removeEventFilter(this);
}

bool DoubleCtrlFilter::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
        onKey(event);
        break;
    // Ctrl+點擊、Ctrl+滾輪是別的操作，不算連按 / Ctrl+click and Ctrl+wheel are other gestures, never a tap.
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::Wheel:
        detector_.interrupt();
        break;
    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}

void DoubleCtrlFilter::onKey(const QEvent* event) {
    const auto* key = static_cast<const QKeyEvent*>(event);
    // 只有 Ctrl 本身，沒有 Shift、Alt 等其他修飾鍵 / Ctrl on its own, with no Shift, Alt or other modifier.
    Qt::KeyboardModifiers others = key->modifiers();
    others.setFlag(Qt::ControlModifier, false);
    const bool alone = key->key() == Qt::Key_Control && others == Qt::NoModifier;
    if (event->type() == QEvent::KeyPress) {
        if (!alone) {
            detector_.interrupt();
        } else if (!key->isAutoRepeat()) {
            detector_.press(key->timestamp());
        }
        return;
    }
    if (key->key() != Qt::Key_Control || key->isAutoRepeat()) {
        return;
    }
    if (!alone || !eligible()) {
        detector_.interrupt();
        detector_.release(key->timestamp());
        return;
    }
    if (detector_.release(key->timestamp())) {
        QTimer::singleShot(0, this, &DoubleCtrlFilter::triggered);
    }
}

bool DoubleCtrlFilter::eligible() const {
    return QApplication::activeModalWidget() == nullptr && QApplication::activePopupWidget() == nullptr
           && QApplication::activeWindow() == window_->window();
}

}  // namespace je
