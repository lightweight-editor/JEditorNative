#include "ui/DataViewPanel.h"

#include "core/Settings.h"
#include "ui/Theme.h"
#include "ui/ToolDock.h"
#include "ui/ToolWindows.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QCheckBox>
#include <QClipboard>
#include <QDockWidget>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMainWindow>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableView>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>

namespace je {

namespace {

// 和 PyCharm 一樣，格式與 Colored 是全域設定 / As in PyCharm, the format and Colored are global settings.
constexpr char kFormatKey[] = "dataView/format";
constexpr char kColoredKey[] = "dataView/colored";
constexpr char kDockName[] = "DataViewDock";
constexpr char kPanelName[] = "dataViewPanel";
constexpr char kFormatSample[] = "%.10e+000";
// 記憶體裡最多留這麼多列，超過就丟掉、捲回來時再要 / At most this many rows stay in memory; past that they
// are dropped and fetched again when scrolled back.
constexpr qsizetype kCachedRows = 20000;
constexpr int kColumnWidth = 90;
constexpr int kMaxColumnWidth = 300;
constexpr int kRowPadding = 4;
constexpr int kFieldPadding = 12;
constexpr int kWindowWidth = 720;
constexpr int kWindowHeight = 420;
// 熱度圖：低值偏藍（240°）、高值偏紅（0°），再和底色混合，深淺主題上的文字都看得清楚。
// The heat map: low values lean blue (240°) and high ones red (0°), mixed into the base colour so text stays
// readable on dark and light themes.
constexpr float kColdHue = 240.0f / 360.0f;
constexpr float kHeatSaturation = 0.75f;
constexpr float kHeatValue = 0.95f;
constexpr float kDarkMix = 0.45f;
constexpr float kLightMix = 0.35f;
constexpr float kDarkLightness = 0.5f;

int clampInt(qint64 value) {
    return static_cast<int>(std::clamp<qint64>(value, 0, INT_MAX));
}

QString shapeText(const DataWindow& window) {
    const QLocale locale;
    const QString type = window.type.isEmpty() ? window.kind : window.type;
    QString text = DataViewPage::tr("%1: %2 rows × %3 columns")
                       .arg(type, locale.toString(window.rowCount), locale.toString(window.columnCount));
    if (window.dimensions.size() > 2) {
        QStringList sizes;
        for (const qint64 size : window.dimensions) {
            sizes.append(QString::number(size));
        }
        text += QStringLiteral("  ") + DataViewPage::tr("shape (%1)").arg(sizes.join(QStringLiteral(", ")));
    }
    return text;
}

QMainWindow* mainWindowOf(QWidget* anchor) {
    for (QWidget* widget = anchor; widget != nullptr; widget = widget->parentWidget()) {
        if (auto* window = qobject_cast<QMainWindow*>(widget)) {
            return window;
        }
    }
    return nullptr;
}

}  // namespace

DataTableModel::DataTableModel(QObject* parent) : QAbstractTableModel(parent) {}

void DataTableModel::reset(const DataWindow& window, qint64 rowOffset) {
    beginResetModel();
    columns_ = window.columns;
    rows_ = std::clamp<qint64>(window.rowCount - rowOffset, 0, kMaxViewRows);
    loaded_.clear();
    inFlight_.clear();
    failed_ = false;
    storeRows(0, window);
    endResetModel();
}

void DataTableModel::clear() {
    beginResetModel();
    columns_.clear();
    rows_ = 0;
    loaded_.clear();
    inFlight_.clear();
    failed_ = false;
    endResetModel();
}

void DataTableModel::addRows(qint64 first, const DataWindow& window) {
    inFlight_.removeIf([first](const std::pair<qint64, qint64>& range) { return range.first == first; });
    if (window.rows.isEmpty()) {
        // 沒有進展的回覆不再重送，免得無限循環 / An answer without progress is not retried, to avoid a loop.
        failed_ = true;
        return;
    }
    const bool dropped = loaded_.size() + window.rows.size() > kCachedRows;
    if (dropped) {
        loaded_.clear();
    }
    storeRows(first, window);
    if (rows_ == 0 || columns_.isEmpty()) {
        return;
    }
    const int top = dropped ? 0 : clampInt(first);
    const int bottom = dropped ? clampInt(rows_ - 1) : clampInt(std::min<qint64>(first + window.rows.size(), rows_) - 1);
    if (top <= bottom) {
        emit dataChanged(index(top, 0), index(bottom, static_cast<int>(columns_.size()) - 1));
        emit headerDataChanged(Qt::Vertical, top, bottom);
    }
}

void DataTableModel::failRows() {
    failed_ = true;
}

void DataTableModel::setNumberFormat(const std::optional<NumberFormat>& format) {
    format_ = format;
    if (rows_ > 0 && !columns_.isEmpty()) {
        emit dataChanged(index(0, 0), index(clampInt(rows_ - 1), static_cast<int>(columns_.size()) - 1), {Qt::DisplayRole});
    }
}

void DataTableModel::setColored(bool colored) {
    colored_ = colored;
    if (rows_ > 0 && !columns_.isEmpty()) {
        emit dataChanged(index(0, 0), index(clampInt(rows_ - 1), static_cast<int>(columns_.size()) - 1), {Qt::BackgroundRole});
    }
}

void DataTableModel::setBaseColor(const QColor& base) {
    base_ = base;
    setColored(colored_);
}

int DataTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : clampInt(rows_);
}

int DataTableModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(columns_.size());
}

QVariant DataTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.column() >= columns_.size()) {
        return {};
    }
    const auto found = loaded_.constFind(index.row());
    if (found == loaded_.cend()) {
        if (role == Qt::DisplayRole) {
            requestRow(index.row());
        }
        return {};
    }
    const QList<DataCell>& cells = found->cells;
    return index.column() < cells.size() ? cellData(cells.at(index.column()), index.column(), role) : QVariant();
}

QVariant DataTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation == Qt::Vertical) {
        // 沒載入的列先不顯示索引：要求只由 data() 發出，表頭量寬度時不會去要最後幾列。
        // Unloaded rows show no label yet: only data() asks for rows, so the header measuring its width never
        // fetches the last rows.
        const auto found = loaded_.constFind(section);
        return role == Qt::DisplayRole && found != loaded_.cend() ? QVariant(found->label) : QVariant();
    }
    if (section < 0 || section >= columns_.size()) {
        return {};
    }
    const DataColumn& column = columns_.at(section);
    // 欄名下面一行是 dtype，和 PyCharm 一樣 / The dtype sits on a second line under the name, as in PyCharm.
    const QString text = column.dtype.isEmpty() ? column.name : QStringLiteral("%1\n%2").arg(column.name, column.dtype);
    if (role == Qt::DisplayRole || !column.hasRange) {
        return role == Qt::DisplayRole || role == Qt::ToolTipRole ? QVariant(text) : QVariant();
    }
    if (role != Qt::ToolTipRole) {
        return {};
    }
    return QString(text + QStringLiteral("\n")
                   + tr("Range: %1 to %2").arg(QString::number(column.minimum), QString::number(column.maximum)));
}

void DataTableModel::requestRow(qint64 row) const {
    if (failed_) {
        return;
    }
    for (const auto& [first, last] : inFlight_) {
        if (row >= first && row < last) {
            return;
        }
    }
    inFlight_.append({row, row + data_view::kPageRows});
    // 不在 data() 裡直接發出要求，延到事件迴圈 / Never request from inside data(): defer to the event loop.
    auto* self = const_cast<DataTableModel*>(this);
    QMetaObject::invokeMethod(self, [self, row] { emit self->rowsNeeded(row); }, Qt::QueuedConnection);
}

void DataTableModel::storeRows(qint64 first, const DataWindow& window) {
    for (qsizetype offset = 0; offset < window.rows.size() && first + offset < rows_; ++offset) {
        loaded_.insert(first + offset, Row{window.index.value(offset), window.rows.at(offset)});
    }
}

QVariant DataTableModel::cellData(const DataCell& cell, int column, int role) const {
    const DataColumn& info = columns_.at(column);
    switch (role) {
    case Qt::DisplayRole:
    case Qt::ToolTipRole:
        return formatDataCell(cell, info, format_);
    case Qt::TextAlignmentRole:
        return ((cell.isNumber ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter).toInt();
    case Qt::BackgroundRole: {
        const double fraction = colored_ ? heatFraction(cell, info) : -1.0;
        return fraction < 0.0 ? QVariant() : QVariant(heatColor(fraction));
    }
    default:
        return {};
    }
}

QColor DataTableModel::heatColor(double fraction) const {
    const QColor tint = QColor::fromHsvF(kColdHue * (1.0f - static_cast<float>(fraction)), kHeatSaturation, kHeatValue);
    const float mix = base_.lightnessF() < kDarkLightness ? kDarkMix : kLightMix;
    const auto blend = [mix](float base, float color) { return base + (color - base) * mix; };
    return QColor::fromRgbF(blend(base_.redF(), tint.redF()), blend(base_.greenF(), tint.greenF()),
                            blend(base_.blueF(), tint.blueF()));
}

DataViewPage::DataViewPage(QWidget* parent) : QWidget(parent), model_(new DataTableModel(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(createBar());
    error_ = new QLabel(this);
    error_->setObjectName(QStringLiteral("dataViewError"));
    error_->setWordWrap(true);
    error_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    error_->setContentsMargins(toolBarMargins());
    error_->hide();
    layout->addWidget(error_);
    createTable();
    layout->addWidget(table_, 1);
    connect(model_, &DataTableModel::rowsNeeded, this, [this](qint64 first) { request(first, false); });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &DataViewPage::refreshColors);
    refreshColors();
    applyFormat();
    model_->setColored(colored_->isChecked());
}

void DataViewPage::setSource(Source source) {
    for (const QMetaObject::Connection& connection : std::as_const(connections_)) {
        disconnect(connection);
    }
    connections_.clear();
    source_ = std::move(source);
    rowOffset_ = 0;
    columnOffset_ = 0;
    slice_.clear();
    sized_ = false;
    model_->clear();
    reload();
}

void DataViewPage::reload() {
    ++generation_;
    request(0, true);
}

void DataViewPage::addSourceConnection(const QMetaObject::Connection& connection) {
    connections_.append(connection);
}

QString DataViewPage::errorText() const {
    return error_->isHidden() ? QString() : error_->text();
}

void DataViewPage::changeEvent(QEvent* event) {
    if (event->type() == QEvent::PaletteChange && table_ != nullptr) {
        refreshColors();
    }
    QWidget::changeEvent(event);
}

QWidget* DataViewPage::createBar() {
    auto* bar = new QWidget(this);
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(toolBarMargins());
    layout->setSpacing(toolBarSpacing());
    shape_ = new QLabel(bar);
    shape_->setObjectName(QStringLiteral("dataViewShape"));
    layout->addWidget(shape_);
    layout->addWidget(createSliceBox(bar));
    firstRow_ = new QSpinBox(bar);
    firstRow_->setPrefix(tr("From row "));
    firstColumn_ = new QSpinBox(bar);
    firstColumn_->setPrefix(tr("From column "));
    for (QSpinBox* spin : {firstRow_, firstColumn_}) {
        spin->setKeyboardTracking(false);
        spin->hide();
        layout->addWidget(spin);
    }
    layout->addStretch(1);
    const std::unique_ptr<QSettings> settings = openSettings();
    auto* formatLabel = new QLabel(tr("Format:"), bar);
    format_ = new QLineEdit(settings->value(QLatin1String(kFormatKey)).toString(), bar);
    format_->setObjectName(QStringLiteral("dataViewFormat"));
    format_->setPlaceholderText(QStringLiteral("%.3f"));
    format_->setMaximumWidth(format_->fontMetrics().horizontalAdvance(QLatin1String(kFormatSample)) + scaled(kFieldPadding));
    formatLabel->setBuddy(format_);
    colored_ = new QCheckBox(tr("Colored"), bar);
    colored_->setChecked(settings->value(QLatin1String(kColoredKey), true).toBool());
    colored_->setToolTip(tr("Colour numeric columns by value"));
    auto* refresh = new QToolButton(bar);
    refresh->setText(tr("Refresh"));
    refresh->setAutoRaise(true);
    for (QWidget* widget : std::initializer_list<QWidget*>{formatLabel, format_, colored_, refresh}) {
        layout->addWidget(widget);
    }
    connect(format_, &QLineEdit::textChanged, this, &DataViewPage::applyFormat);
    connect(format_, &QLineEdit::editingFinished, this,
            [this] { openSettings()->setValue(QLatin1String(kFormatKey), format_->text().trimmed()); });
    connect(colored_, &QCheckBox::toggled, this, [this](bool colored) {
        openSettings()->setValue(QLatin1String(kColoredKey), colored);
        model_->setColored(colored);
    });
    connect(refresh, &QToolButton::clicked, this, &DataViewPage::reload);
    connect(firstRow_, &QSpinBox::valueChanged, this, [this](int value) {
        rowOffset_ = value;
        reload();
    });
    connect(firstColumn_, &QSpinBox::valueChanged, this, [this](int value) {
        columnOffset_ = value;
        sized_ = false;
        reload();
    });
    return bar;
}

QWidget* DataViewPage::createSliceBox(QWidget* parent) {
    sliceBox_ = new QWidget(parent);
    sliceLayout_ = new QHBoxLayout(sliceBox_);
    sliceLayout_->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel(tr("Slice:"), sliceBox_);
    label->setToolTip(tr("The index of each leading dimension"));
    sliceLayout_->addWidget(label);
    sliceBox_->hide();
    return sliceBox_;
}

void DataViewPage::createTable() {
    table_ = new QTableView(this);
    table_->setObjectName(QStringLiteral("dataViewTable"));
    table_->setModel(model_);
    table_->setWordWrap(false);
    table_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    // 固定列高（由字型決定），表頭不必量每一列 / A fixed row height from the font, so the header never measures each row.
    QHeaderView* rows = table_->verticalHeader();
    rows->setSectionResizeMode(QHeaderView::Fixed);
    rows->setDefaultSectionSize(uiUnit() + scaled(kRowPadding));
    rows->setDefaultAlignment(Qt::AlignRight | Qt::AlignVCenter);
    table_->horizontalHeader()->setDefaultSectionSize(scaled(kColumnWidth));
    auto* copy = new QAction(tr("Copy"), table_);
    copy->setShortcut(QKeySequence::Copy);
    copy->setShortcutContext(Qt::WidgetShortcut);
    connect(copy, &QAction::triggered, this, &DataViewPage::copySelection);
    table_->addAction(copy);
    table_->setContextMenuPolicy(Qt::ActionsContextMenu);
}

void DataViewPage::request(qint64 first, bool header) {
    if (!source_.fetch) {
        return;
    }
    const qint64 columns = header ? source_.columnLimit : std::max<qint64>(model_->columnCount(), 1);
    const DataRequest wanted{rowOffset_ + first, data_view::kPageRows, columnOffset_, columns, slice_, header, source_.maxChars};
    const quint64 generation = generation_;
    source_.fetch(wanted, this, [this, generation, first, header](const DataWindow& window) {
        if (generation != generation_) {
            return;
        }
        if (header) {
            applyHeader(window);
        } else {
            applyRows(first, window);
        }
    });
}

void DataViewPage::applyHeader(const DataWindow& window) {
    if (!window.error.isEmpty()) {
        model_->clear();
        shape_->clear();
        showError(window.error);
        return;
    }
    // 資料變短了，原本的起點已經在範圍外：從頭看 / The data got shorter and the start is out of range: start over.
    if ((rowOffset_ > 0 && rowOffset_ >= window.rowCount) || (columnOffset_ > 0 && columnOffset_ >= window.columnCount)) {
        rowOffset_ = rowOffset_ >= window.rowCount ? 0 : rowOffset_;
        columnOffset_ = columnOffset_ >= window.columnCount ? 0 : columnOffset_;
        reload();
        return;
    }
    error_->hide();
    totalRows_ = window.rowCount;
    totalColumns_ = window.columnCount;
    slice_ = window.slice;
    updateSlice(window);
    updateOffsets(window);
    shape_->setText(shapeText(window));
    // 每個敘述後都會重新載入；捲動位置與欄寬留著 / Reloaded after every statement: scroll positions and column
    // widths are kept.
    const int top = table_->verticalScrollBar()->value();
    const int left = table_->horizontalScrollBar()->value();
    QList<int> widths;
    for (int column = 0; sized_ && column < model_->columnCount(); ++column) {
        widths.append(table_->columnWidth(column));
    }
    model_->reset(window, rowOffset_);
    if (!sized_) {
        sized_ = true;
        table_->resizeColumnsToContents();
        for (int column = 0; column < model_->columnCount(); ++column) {
            table_->setColumnWidth(column, std::min(table_->columnWidth(column), scaled(kMaxColumnWidth)));
        }
    } else if (widths.size() == model_->columnCount()) {
        for (int column = 0; column < widths.size(); ++column) {
            table_->setColumnWidth(column, widths.at(column));
        }
    }
    table_->verticalScrollBar()->setValue(top);
    table_->horizontalScrollBar()->setValue(left);
}

void DataViewPage::applyRows(qint64 first, const DataWindow& window) {
    if (!window.error.isEmpty()) {
        model_->failRows();
        showError(window.error);
        return;
    }
    if (window.rowCount != totalRows_ || window.columnCount != totalColumns_) {
        reload();
        return;
    }
    model_->addRows(first, window);
}

void DataViewPage::showError(const QString& text) {
    error_->setText(text);
    error_->show();
}

void DataViewPage::updateSlice(const DataWindow& window) {
    const qsizetype leading = std::max<qsizetype>(window.dimensions.size() - 2, 0);
    sliceBox_->setVisible(leading > 0);
    while (sliceSpins_.size() > leading) {
        QSpinBox* spin = sliceSpins_.takeLast();
        spin->hide();
        spin->deleteLater();
    }
    while (sliceSpins_.size() < leading) {
        auto* spin = new QSpinBox(sliceBox_);
        spin->setKeyboardTracking(false);
        const qsizetype axis = sliceSpins_.size();
        connect(spin, &QSpinBox::valueChanged, this, [this, axis](int value) {
            while (slice_.size() <= axis) {
                slice_.append(0);
            }
            slice_[axis] = value;
            reload();
        });
        sliceLayout_->addWidget(spin);
        sliceSpins_.append(spin);
    }
    for (qsizetype axis = 0; axis < leading; ++axis) {
        const QSignalBlocker blocker(sliceSpins_.at(axis));
        sliceSpins_.at(axis)->setRange(0, clampInt(window.dimensions.at(axis) - 1));
        sliceSpins_.at(axis)->setValue(clampInt(window.slice.value(axis)));
    }
}

void DataViewPage::updateOffsets(const DataWindow& window) {
    const QSignalBlocker rowBlocker(firstRow_);
    const QSignalBlocker columnBlocker(firstColumn_);
    firstRow_->setVisible(window.rowCount > DataTableModel::kMaxViewRows || rowOffset_ > 0);
    firstRow_->setRange(0, clampInt(window.rowCount - 1));
    firstRow_->setValue(clampInt(rowOffset_));
    firstColumn_->setVisible(window.columnCount > source_.columnLimit || columnOffset_ > 0);
    firstColumn_->setRange(0, clampInt(window.columnCount - 1));
    firstColumn_->setValue(clampInt(columnOffset_));
}

void DataViewPage::applyFormat() {
    const QString text = format_->text().trimmed();
    const std::optional<NumberFormat> format = parseNumberFormat(text);
    const bool valid = text.isEmpty() || format.has_value();
    QPalette colors;
    if (!valid) {
        colors.setColor(QPalette::Text, currentTheme().errorUnderline);
    }
    format_->setPalette(colors);
    format_->setToolTip(valid ? tr("Float format, such as %.3f, %.2e or %d")
                              : tr("Not a valid format: use one such as %.3f, %.2e, %g or %d"));
    if (valid) {
        model_->setNumberFormat(format);
    }
}

void DataViewPage::refreshColors() {
    model_->setBaseColor(table_->palette().color(QPalette::Base));
}

void DataViewPage::copySelection() const {
    QModelIndexList indexes = table_->selectionModel()->selectedIndexes();
    std::sort(indexes.begin(), indexes.end());
    QString text;
    int row = -1;
    for (const QModelIndex& index : std::as_const(indexes)) {
        if (row >= 0) {
            text += index.row() != row ? u'\n' : u'\t';
        }
        row = index.row();
        text += index.data().toString();
    }
    if (!text.isEmpty()) {
        QGuiApplication::clipboard()->setText(text);
    }
}

DataViewPanel::DataViewPanel(QWidget* parent) : QWidget(parent), tabs_(new QTabWidget(this)) {
    setObjectName(QLatin1String(kPanelName));
    tabs_->setTabsClosable(true);
    tabs_->setDocumentMode(true);
    tabs_->setMovable(true);
    tabs_->setElideMode(Qt::ElideMiddle);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tabs_);
    connect(tabs_, &QTabWidget::tabCloseRequested, this, [this](int index) {
        QWidget* page = tabs_->widget(index);
        tabs_->removeTab(index);
        page->deleteLater();
        // 最後一個分頁關掉時工具視窗也收起來 / Closing the last tab hides the tool window too.
        if (auto* dock = qobject_cast<QDockWidget*>(parentWidget()); dock != nullptr && tabs_->count() == 0) {
            dock->hide();
        }
    });
}

DataViewPage* DataViewPanel::open(const DataViewPage::Source& source) {
    for (int index = 0; index < tabs_->count(); ++index) {
        auto* page = qobject_cast<DataViewPage*>(tabs_->widget(index));
        if (page != nullptr && page->source().owner == source.owner && page->source().title == source.title) {
            tabs_->setCurrentIndex(index);
            page->setSource(source);
            return page;
        }
    }
    auto* page = new DataViewPage(tabs_);
    const int index = tabs_->addTab(page, source.title);
    tabs_->setTabToolTip(index, source.title);
    tabs_->setCurrentIndex(index);
    page->setSource(source);
    return page;
}

DataViewPanel* DataViewPanel::forWindow(QWidget* anchor) {
    QMainWindow* mainWindow = mainWindowOf(anchor);
    if (mainWindow == nullptr) {
        // 不在主視窗裡（例如測試）：用一個獨立的工具視窗 / Not inside a main window (tests, say): a separate tool window.
        QWidget* top = anchor->window();
        auto* panel = top->findChild<DataViewPanel*>(QLatin1String(kPanelName), Qt::FindDirectChildrenOnly);
        if (panel == nullptr) {
            panel = new DataViewPanel(top);
            panel->setWindowFlag(Qt::Tool);
            panel->setWindowTitle(tr("Data View"));
            panel->resize(scaled(kWindowWidth), scaled(kWindowHeight));
        }
        panel->show();
        panel->raise();
        return panel;
    }
    auto* dock = mainWindow->findChild<QDockWidget*>(QLatin1String(kDockName), Qt::FindDirectChildrenOnly);
    if (dock == nullptr) {
        // 第一次用時才建立，平常不花記憶體；位置照上次保存的版面 / Created on first use, so it costs nothing
        // otherwise; placed where the saved layout had it.
        dock = new ToolDock(tr("Data View"), mainWindow);
        dock->setObjectName(QLatin1String(kDockName));
        dock->setWidget(new DataViewPanel(dock));
        if (!mainWindow->restoreDockWidget(dock)) {
            mainWindow->addDockWidget(Qt::RightDockWidgetArea, dock);
        }
        if (auto* tools = mainWindow->findChild<ToolWindows*>(QString(), Qt::FindDirectChildrenOnly)) {
            tools->addDock(QStringLiteral("dataView"), dock);
        }
    }
    dock->show();
    dock->raise();
    return qobject_cast<DataViewPanel*>(dock->widget());
}

QString DataViewPanel::actionText(const QString& typeName, const QString& valuePreview) {
    if (!isDataViewType(typeName, valuePreview)) {
        return {};
    }
    return isDataFrameType(typeName) ? tr("View as DataFrame") : tr("View as Array");
}

}  // namespace je
