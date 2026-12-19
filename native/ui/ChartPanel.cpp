#include "ui/ChartPanel.h"

#include "core/BackgroundTasks.h"
#include "ui/ChartView.h"
#include "ui/UiMetrics.h"

#include <QAbstractTableModel>
#include <QComboBox>
#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTableView>
#include <QThreadPool>
#include <QToolBar>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <cmath>
#include <utility>

namespace je {

namespace {

void retireTable(ChartTable table) {
    // 類別欄可含數萬個字串，交給背景執行緒釋放，避免換圖時停頓。
    // Thousands of category labels can outlive a plot. Reclaim large tables away from the UI.
    constexpr int kRetireCells = 10000;
    if (table.rows * table.columns.size() >= kRetireCells && !QCoreApplication::closingDown()) {
        QThreadPool::globalInstance()->start([table = std::move(table)]() mutable { table.columns.clear(); });
    }
}

struct Preview {
    ChartTable table;
    ChartSeries series;
};

QString errorMessage(const ChartTable& data) {
    using Error = ChartTable::Error;
    switch (data.error) {
    case Error::Cancelled: return ChartPanel::tr("Cancelled");
    case Error::CannotRead: return ChartPanel::tr("Cannot read the data file.");
    case Error::InvalidUtf8: return ChartPanel::tr("Choose a UTF-8 CSV or TSV file.");
    case Error::InvalidWidth: return ChartPanel::tr("Record %1 has a different number of columns.").arg(data.record);
    case Error::InvalidQuote: return ChartPanel::tr("Check the quotation marks in record %1.").arg(data.record);
    case Error::TooLarge:
        return ChartPanel::tr("Chart limit exceeded. Select a smaller range or open a file up to 2 MiB "
                              "(20,000 rows, 64 columns, 120,000 cells, 4,096 characters per cell).");
    case Error::NoNumbers: return ChartPanel::tr("Include a numeric column. Blank values are allowed.");
    case Error::None: return {};
    }
    return {};
}

QComboBox* selector(QWidget* owner, const QString& name, const QString& description) {
    constexpr int kMinSelector = 4;
    auto* box = new QComboBox(owner);
    box->setObjectName(name);
    box->setAccessibleName(description);
    box->setToolTip(description);
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(kMinSelector);
    box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return box;
}

}  // namespace

class ChartTableModel final : public QAbstractTableModel {
public:
    explicit ChartTableModel(QObject* parent) : QAbstractTableModel(parent) {}
    ~ChartTableModel() override { retireTable(std::move(table_)); }
    const ChartTable& table() const { return table_; }

    void replace(ChartTable next) {
        beginResetModel();
        retireTable(std::exchange(table_, std::move(next)));
        endResetModel();
    }

    int rowCount(const QModelIndex& parent) const override { return parent.isValid() ? 0 : table_.rows; }
    int columnCount(const QModelIndex& parent) const override {
        return parent.isValid() ? 0 : static_cast<int>(table_.columns.size());
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (role == Qt::DisplayRole && orientation == Qt::Horizontal && section >= 0 && section < table_.columns.size()) {
            return table_.columns[section].name;
        }
        return QAbstractTableModel::headerData(section, orientation, role);
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (role != Qt::DisplayRole || !index.isValid()) {
            return {};
        }
        const auto& column = table_.columns[index.column()];
        if (!column.numeric()) {
            return column.labels[index.row()];
        }
        constexpr int kDigits = 15;
        const auto value = column.values[index.row()];
        return std::isfinite(value) ? QString::number(value, 'g', kDigits) : QString();
    }

private:
    ChartTable table_;
};

ChartPanel::ChartPanel(QWidget* parent)
    : QWidget(parent), pages_(new QStackedWidget(this)), message_(new QLabel(pages_)), status_(new QLabel(this)),
      chart_(new ChartView(pages_)), table_(new QTableView(pages_)), data_(new ChartTableModel(this)),
      x_(selector(this, "chartXAxis", tr("X axis"))), y_(selector(this, "chartYAxis", tr("Y axis"))),
      style_(selector(this, "chartStyle", tr("Chart type"))) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    createTools();
    message_->setObjectName("chartMessage");
    message_->setWordWrap(true);
    message_->setAlignment(Qt::AlignCenter);
    message_->setTextFormat(Qt::PlainText);
    message_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    table_->setModel(data_);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    table_->setAlternatingRowColors(true);
    pages_->addWidget(message_);
    pages_->addWidget(chart_);
    pages_->addWidget(table_);
    column->addWidget(pages_, 1);
    status_->setTextFormat(Qt::PlainText);
    constexpr int kStatusMarginX = 8;
    constexpr int kStatusMarginY = 2;
    status_->setContentsMargins(scaled(kStatusMarginX), scaled(kStatusMarginY), scaled(kStatusMarginX), scaled(kStatusMarginY));
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    column->addWidget(status_);
    connect(chart_, &ChartView::pointActivated, this, [this](int row) {
        toggle_->setChecked(true);
        table_->setCurrentIndex(data_->index(row - 1, y_->currentData().toInt()));
        table_->selectRow(row - 1);
    });
    connect(chart_, &ChartView::exported, this, [this](const QString& error) {
        save_->setEnabled(!chart_->series().points.isEmpty());
        status_->setText(error.isEmpty() ? tr("Chart saved") : error);
    });
    clear();
}

ChartPanel::~ChartPanel() {
    if (request_) {
        request_->store(true);
    }
}

void ChartPanel::createTools() {
    auto* row = new QHBoxLayout;
    constexpr int kToolSpacing = 4;
    row->setSpacing(scaled(kToolSpacing));
    row->setContentsMargins(0, 0, scaled(kToolSpacing), 0);
    auto* actions = new QToolBar(this);
    actions->setToolButtonStyle(Qt::ToolButtonTextOnly);
    actions->addAction(tr("Open CSV or TSV…"), this, &ChartPanel::browse);
    actions->addAction(tr("From Editor"), this, &ChartPanel::editorRequested);
    toggle_ = actions->addAction(tr("Table"));
    toggle_->setCheckable(true);
    connect(toggle_, &QAction::toggled, this, [this](bool show) {
        pages_->setCurrentWidget(show ? static_cast<QWidget*>(table_) : chart_);
    });
    save_ = actions->addAction(tr("Save PNG…"), this, &ChartPanel::save);
    row->addWidget(actions);
    row->addWidget(new QLabel(QStringLiteral("X"), this));
    row->addWidget(x_, 1);
    row->addWidget(new QLabel(QStringLiteral("Y"), this));
    row->addWidget(y_, 1);
    row->addWidget(style_, 1);
    style_->addItem(tr("Line chart"), static_cast<int>(ChartView::Kind::Line));
    style_->addItem(tr("Bars"), static_cast<int>(ChartView::Kind::Bars));
    style_->addItem(tr("Scatter"), static_cast<int>(ChartView::Kind::Scatter));
    connect(style_, &QComboBox::currentIndexChanged, this, [this] {
        chart_->setKind(static_cast<ChartView::Kind>(style_->currentData().toInt()));
        toggle_->setChecked(false);
    });
    connect(x_, &QComboBox::currentIndexChanged, this, &ChartPanel::draw);
    connect(y_, &QComboBox::currentIndexChanged, this, &ChartPanel::draw);
    static_cast<QVBoxLayout*>(layout())->addLayout(row);
}

void ChartPanel::browse() {
    auto* dialog = new QFileDialog(this, tr("Open CSV or TSV…"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setFileMode(QFileDialog::ExistingFile);
    dialog->setNameFilter(tr("Chart data (*.csv *.tsv *.txt)"));
    connect(dialog, &QFileDialog::fileSelected, this, &ChartPanel::loadFile);
    dialog->open();
}

void ChartPanel::save() {
    auto* dialog = new QFileDialog(this, tr("Save PNG…"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setAcceptMode(QFileDialog::AcceptSave);
    dialog->setNameFilter(tr("PNG image (*.png)"));
    dialog->setDefaultSuffix(QStringLiteral("png"));
    connect(dialog, &QFileDialog::fileSelected, this, [this](const QString& path) {
        save_->setEnabled(false);
        chart_->savePng(path);
    });
    dialog->open();
}

void ChartPanel::clear() {
    if (request_) {
        request_->store(true);
        request_.reset();
    }
    data_->replace({});
    title_.clear();
    chooseAxes();
    status_->clear();
    showMessage(tr("Open a CSV or TSV file, or chart selected text from the editor."));
}

void ChartPanel::loadText(const QString& title, const QString& text, qsizetype start, qsizetype length) {
    load(title, [text, start, length](const std::atomic_bool& cancel) {
        return parseChartData(QStringView(text).mid(start, length), cancel);
    });
}

void ChartPanel::loadFile(const QString& path) {
    load(QFileInfo(path).fileName(), [path](const std::atomic_bool& cancel) { return readChartData(path, cancel); });
}

std::shared_ptr<std::atomic_bool> ChartPanel::nextRequest() {
    if (request_) {
        request_->store(true);
    }
    request_ = std::make_shared<std::atomic_bool>(false);
    showMessage(tr("Preparing chart…"));
    return request_;
}

void ChartPanel::load(const QString& title, std::function<ChartTable(const std::atomic_bool&)> read) {
    clear();
    title_ = title;
    const auto token = nextRequest();
    auto* watcher = new QFutureWatcher<Preview>(this);
    BackgroundTasks::instance().watch(watcher, tr("Prepare chart"), [token] { token->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token] {
        watcher->deleteLater();
        auto result = watcher->future().takeResult();
        if (request_ != token) {
            retireTable(std::move(result.table));
            return;
        }
        if (token->load() || result.table.error != ChartTable::Error::None) {
            showMessage(token->load() ? tr("Cancelled") : errorMessage(result.table));
            retireTable(std::move(result.table));
            return;
        }
        data_->replace(std::move(result.table));
        chooseAxes();
        present(std::move(result.series));
    });
    watcher->setFuture(QtConcurrent::run([read = std::move(read), token] {
        auto table = read(*token);
        auto series = chartSeries(table, table.defaultX, table.defaultY, *token);
        return Preview{std::move(table), std::move(series)};
    }));
}

void ChartPanel::chooseAxes() {
    const auto& table = data_->table();
    const QSignalBlocker blockX(x_);
    const QSignalBlocker blockY(y_);
    x_->clear();
    y_->clear();
    x_->addItem(tr("Row"), -1);
    for (int i = 0; i < table.columns.size(); ++i) {
        const auto& column = table.columns[i];
        x_->addItem(column.name, i);
        if (column.numeric()) {
            y_->addItem(column.name, i);
        }
    }
    x_->setCurrentIndex(x_->findData(table.defaultX));
    y_->setCurrentIndex(y_->findData(table.defaultY));
    x_->setEnabled(table.rows > 0);
    y_->setEnabled(table.rows > 0);
}

void ChartPanel::draw() {
    const auto token = nextRequest();
    auto* watcher = new QFutureWatcher<ChartSeries>(this);
    BackgroundTasks::instance().watch(watcher, tr("Prepare chart"), [token] { token->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token] {
        watcher->deleteLater();
        if (request_ != token) {
            return;
        }
        if (token->load()) {
            showMessage(tr("Cancelled"));
        } else {
            present(watcher->future().takeResult());
        }
    });
    watcher->setFuture(QtConcurrent::run([table = data_->table(), x = x_->currentData().toInt(),
                                           y = y_->currentData().toInt(), token] {
        return chartSeries(table, x, y, *token);
    }));
}

void ChartPanel::present(ChartSeries series) {
    if (series.points.isEmpty()) {
        showMessage(tr("No rows contain values for both axes."));
        return;
    }
    auto status = tr("%1  •  %2 of %3 points").arg(title_, QString::number(series.points.size()), QString::number(series.total));
    if (series.missing) {
        status += tr("  •  %1 rows with blanks omitted").arg(series.missing);
    }
    status_->setText(status);
    chart_->setSeries(std::move(series));
    pages_->setCurrentWidget(chart_);
    toggle_->setEnabled(true);
    style_->setEnabled(true);
    save_->setEnabled(true);
}

void ChartPanel::showMessage(const QString& text) {
    toggle_->setChecked(false);
    toggle_->setEnabled(false);
    style_->setEnabled(false);
    save_->setEnabled(false);
    chart_->setSeries({});
    message_->setText(text);
    status_->setText(title_);
    pages_->setCurrentWidget(message_);
}

}  // namespace je
