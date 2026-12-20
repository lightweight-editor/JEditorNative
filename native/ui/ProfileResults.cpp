#include "ui/ProfileResults.h"
#include "ui/ItemViewKeys.h"

#include "ui/ChartView.h"
#include "ui/UiMetrics.h"

#include <QAbstractTableModel>
#include <QCheckBox>
#include <QComboBox>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableView>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <memory>
#include <utility>

namespace je {

namespace {

using Column = ProfileColumn;
constexpr int kFilterDelayMs = 100;
constexpr int kHistoryLimit = 32;
constexpr int kPrecision = 5;
constexpr double kMilliseconds = 1000.0;
constexpr double kMicroseconds = 1e6;
// 以下像素以 16 像素行高設計，用 scaled() 換算 / The pixel sizes below are designed for a 16-pixel
// line height and converted with scaled().
constexpr int kRowPadding = 6;
constexpr int kTableWidth = 560;
constexpr int kDetailWidth = 420;
constexpr int kBarMarginX = 4;
constexpr int kBarMarginY = 2;
constexpr int kBarSpacing = 6;

QString milliseconds(double seconds) {
    return QString::number(seconds * kMilliseconds, 'g', kPrecision);
}

QString heading(Column column) {
    switch (column) {
    case Column::Name: return ProfileResults::tr("Function");
    case Column::Calls: return ProfileResults::tr("Calls");
    case Column::Self: return ProfileResults::tr("Self (ms)");
    case Column::Total: return ProfileResults::tr("Total (ms)");
    case Column::Source: return ProfileResults::tr("Source");
    case Column::Count: break;
    }
    return {};
}

void setupTable(QTableView* view, QAbstractTableModel* model, const QString& name) {
    constexpr int kWidths[] = {144, 62, 88, 90, 128};
    view->setObjectName(name);
    view->setModel(model);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setShowGrid(false);
    view->setAlternatingRowColors(true);
    view->verticalHeader()->hide();
    view->verticalHeader()->setDefaultSectionSize(view->fontMetrics().height() + scaled(kRowPadding));
    for (int i = 0; i < static_cast<int>(Column::Count); ++i) {
        view->setColumnWidth(i, scaled(kWidths[i]));
    }
    view->horizontalHeader()->setStretchLastSection(true);
    view->horizontalHeader()->setSortIndicator(static_cast<int>(Column::Self), Qt::DescendingOrder);
    view->setSortingEnabled(true);
}

}  // namespace

class ProfileModel final : public QAbstractTableModel {
public:
    ProfileModel(const ProfileReport& report, QObject* parent) : QAbstractTableModel(parent), report_(report) {}
    ~ProfileModel() override { cancel(); }

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(selection_.rows.size());
    }

    int columnCount(const QModelIndex& parent) const override {
        return parent.isValid() ? 0 : static_cast<int>(Column::Count);
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
            return heading(static_cast<Column>(section));
        }
        if (role == Qt::ToolTipRole && section == static_cast<int>(Column::Self)) {
            return ProfileResults::tr("Time spent in the function itself");
        }
        if (role == Qt::ToolTipRole && section == static_cast<int>(Column::Total)) {
            return ProfileResults::tr("Time including functions called from here");
        }
        return {};
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid()) {
            return {};
        }
        const auto& row = selection_.rows[index.row()];
        const auto& node = report_.functions[row.function];
        const auto column = static_cast<Column>(index.column());
        if (role == Qt::TextAlignmentRole && column != Column::Name && column != Column::Source) {
            return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
        }
        if (role == Qt::ToolTipRole) {
            auto text = node.name;
            // 取樣式分析器沒有呼叫次數，不顯示每次呼叫的時間。
            // A sampling profiler has no call counts, so there is no time per call.
            if (row.timing.calls > 0) {
                const auto micros = row.timing.selfSeconds * kMicroseconds / static_cast<double>(row.timing.calls);
                text += u'\n' + ProfileResults::tr("%1 µs self time per call").arg(QString::number(micros, 'g', kPrecision));
            }
            if (node.recursiveCalls > 0) {
                text += u'\n' + ProfileResults::tr("%1 recursive calls in total").arg(node.recursiveCalls);
            }
            if (!node.path.isEmpty()) {
                text += u'\n' + node.path + u':' + QString::number(node.line);
            }
            return Qt::convertFromPlainText(text);
        }
        if (role == Qt::DisplayRole) {
            switch (column) {
            case Column::Name: return node.name;
            case Column::Calls: return row.timing.calls;
            case Column::Self: return milliseconds(row.timing.selfSeconds);
            case Column::Total: return milliseconds(row.timing.totalSeconds);
            case Column::Source: return row.source;
            case Column::Count: break;
            }
        }
        return {};
    }

    int functionAt(int row) const {
        return row >= 0 && row < rowCount() ? selection_.rows[row].function : -1;
    }

    int rowFor(int id) const {
        for (int row = 0; row < rowCount(); ++row) {
            if (selection_.rows[row].function == id) {
                return row;
            }
        }
        return -1;
    }

    const QList<int>& hotspots() const { return selection_.hotspots; }

    void cancel() {
        if (cancel_) {
            cancel_->store(true);
        }
    }

    void request(ProfileQuery query, const QHeaderView* header) {
        cancel();
        query.column = static_cast<Column>(header->sortIndicatorSection());
        query.order = header->sortIndicatorOrder();
        cancel_ = std::make_shared<std::atomic_bool>(false);
        auto* watcher = new QFutureWatcher<ProfileSelection>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel = cancel_] {
            watcher->deleteLater();
            if (!cancel->load()) {
                beginResetModel();
                selection_ = watcher->future().takeResult();
                endResetModel();
            }
        });
        // 快速換欄或連續輸入時，只有最後一份查詢可以更新畫面。
        // Rapid typing and column changes can overtake an earlier query.
        watcher->setFuture(QtConcurrent::run([report = report_, query = std::move(query), cancel = cancel_] {
            return queryProfile(report, query, *cancel);
        }));
    }

private:
    const ProfileReport report_;
    ProfileSelection selection_;
    std::shared_ptr<std::atomic_bool> cancel_;
};

ProfileResults::ProfileResults(const ProfileReport& report, QWidget* parent)
    : QWidget(parent), report_(report), filter_(new QLineEdit(this)), project_(new QCheckBox(tr("Project only"), this)),
      mode_(new QComboBox(this)), back_(new QToolButton(this)), source_(new QToolButton(this)),
      table_(new QTableView(this)), functions_(new ProfileModel(report, table_)), detail_(new QStackedWidget(this)),
      links_(new QTableView(detail_)), related_(new ProfileModel(report, links_)), chart_(new ChartView(detail_)),
      empty_(new QLabel(detail_)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    createTools();
    setupTable(table_, functions_, "profileFunctions");
    setupTable(links_, related_, "profileRelations");
    links_->setColumnHidden(static_cast<int>(Column::Source), true);
    // 取樣結果沒有次數，整欄隱藏比顯示一排 0 清楚。
    // Sampled reports have no counts. Hiding the column is clearer than a column of zeros.
    table_->setColumnHidden(static_cast<int>(Column::Calls), !report_.counted);
    links_->setColumnHidden(static_cast<int>(Column::Calls), !report_.counted);
    links_->horizontalHeader()->setStretchLastSection(false);
    links_->horizontalHeader()->setSectionResizeMode(static_cast<int>(Column::Name), QHeaderView::Stretch);
    links_->setToolTip(tr("Activate a row to inspect that function."));
    empty_->setObjectName("profileEmpty");
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setTextFormat(Qt::PlainText);
    empty_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    chart_->setKind(ChartView::Kind::Ranked);
    detail_->addWidget(chart_);
    detail_->addWidget(links_);
    detail_->addWidget(empty_);
    auto* splitter = new QSplitter(this);
    splitter->addWidget(table_);
    splitter->addWidget(detail_);
    splitter->setSizes({scaled(kTableWidth), scaled(kDetailWidth)});
    layout->addWidget(splitter, 1);
    connectTables();
    refresh();
}

void ProfileResults::createTools() {
    auto* row = new QHBoxLayout;
    row->setContentsMargins(scaled(kBarMarginX), scaled(kBarMarginY), scaled(kBarMarginX), scaled(kBarMarginY));
    row->setSpacing(scaled(kBarSpacing));
    filter_->setObjectName("profileFilter");
    filter_->setPlaceholderText(tr("Filter by function or file"));
    filter_->setClearButtonEnabled(true);
    filter_->setMaxLength(256);
    project_->setObjectName("profileProject");
    project_->setChecked(std::any_of(report_.functions.cbegin(), report_.functions.cend(), [](const auto& node) {
        return node.inProject;
    }));
    mode_->setObjectName("profileDetails");
    mode_->addItems({tr("Hot spots"), tr("Callers"), tr("Callees")});
    back_->setObjectName("profileBack");
    back_->setText(tr("Back"));
    back_->setEnabled(false);
    source_->setText(tr("Open Source"));
    source_->setEnabled(false);
    row->addWidget(filter_, 1);
    row->addWidget(project_);
    row->addWidget(source_);
    row->addWidget(back_);
    row->addWidget(mode_);
    static_cast<QVBoxLayout*>(layout())->addLayout(row);
    auto* delay = new QTimer(this);
    delay->setSingleShot(true);
    delay->setInterval(kFilterDelayMs);
    connect(filter_, &QLineEdit::textChanged, this, [delay] { delay->start(); });
    connect(delay, &QTimer::timeout, this, &ProfileResults::refresh);
    connect(project_, &QCheckBox::toggled, this, &ProfileResults::refresh);
    connect(mode_, &QComboBox::currentIndexChanged, this, &ProfileResults::details);
    connect(source_, &QToolButton::clicked, this, &ProfileResults::openSource);
    connect(back_, &QToolButton::clicked, this, [this] {
        if (!history_.isEmpty()) {
            reveal(history_.takeLast());
            back_->setEnabled(!history_.isEmpty());
        }
    });
}

void ProfileResults::connectTables() {
    connect(table_->horizontalHeader(), &QHeaderView::sortIndicatorChanged, this, &ProfileResults::refresh);
    connect(links_->horizontalHeader(), &QHeaderView::sortIndicatorChanged, this, &ProfileResults::details);
    connect(functions_, &QAbstractItemModel::modelReset, this, &ProfileResults::publish);
    connect(related_, &QAbstractItemModel::modelReset, this, [this] {
        detail_->setCurrentWidget(links_);
        links_->setEnabled(true);
    });
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged, this, [this](const QModelIndex& row) {
        if (row.isValid()) {
            focus_ = functions_->functionAt(row.row());
            details();
        }
    });
    activateOnReturn(table_);
    connect(table_, &QTableView::activated, this, [this](const QModelIndex& row) {
        table_->setCurrentIndex(row.siblingAtColumn(0));
        openSource();
    });
    activateOnReturn(links_);
    connect(links_, &QTableView::activated, this, [this](const QModelIndex& row) {
        drillInto(related_->functionAt(row.row()));
    });
    connect(chart_, &ChartView::pointActivated, this, &ProfileResults::drillInto);
}

void ProfileResults::refresh() {
    ProfileQuery query;
    query.filter = filter_->text();
    query.projectOnly = project_->isChecked();
    functions_->request(std::move(query), table_->horizontalHeader());
}

void ProfileResults::publish() {
    ChartSeries series;
    series.xName = tr("Function");
    series.yName = tr("Self (ms)");
    series.categorical = true;
    for (const int index : functions_->hotspots()) {
        const auto& node = report_.functions[index];
        series.points.append({0, node.timing.selfSeconds * kMilliseconds, node.name, index});
    }
    series.total = static_cast<int>(series.points.size());
    chart_->setSeries(std::move(series));
    if (functions_->rowCount() == 0) {
        focus_ = -1;
        details();
    } else {
        reveal(functions_->rowFor(focus_) < 0 ? functions_->functionAt(0) : focus_);
    }
}

void ProfileResults::details() {
    related_->cancel();
    source_->setEnabled(focus_ >= 0 && !report_.functions[focus_].path.isEmpty());
    if (focus_ < 0) {
        // 很短的取樣執行可能沒有任何樣本 / A very short sampled run may record no sample at all.
        empty_->setText(report_.functions.isEmpty() ? tr("No samples recorded") : tr("No matching functions"));
        detail_->setCurrentWidget(empty_);
        return;
    }
    if (mode_->currentIndex() == 0) {
        detail_->setCurrentWidget(chart_);
        return;
    }
    const auto& node = report_.functions[focus_];
    const bool callers = mode_->currentIndex() == 1;
    if ((callers ? node.incoming : node.outgoing).isEmpty()) {
        empty_->setText(callers ? tr("No callers recorded") : tr("No callees recorded"));
        detail_->setCurrentWidget(empty_);
        return;
    }
    ProfileQuery query;
    query.scope = callers ? ProfileQuery::Scope::Callers : ProfileQuery::Scope::Callees;
    query.focus = focus_;
    links_->setEnabled(false);
    related_->request(std::move(query), links_->horizontalHeader());
}

void ProfileResults::drillInto(int index) {
    if (index >= 0 && index < report_.functions.size() && index != focus_) {
        if (history_.size() >= kHistoryLimit) {
            history_.removeFirst();
        }
        history_.append(focus_);
        back_->setEnabled(true);
        reveal(index);
    }
}

void ProfileResults::reveal(int index) {
    const int row = functions_->rowFor(index);
    if (row >= 0) {
        table_->setCurrentIndex(functions_->index(row, 0));
        table_->scrollTo(table_->currentIndex());
        return;
    }
    // 被選取的相鄰函式可能在專案外或被篩選器隱藏。
    // A selected neighbour may live outside the project or be hidden by the text filter.
    const QSignalBlocker filterBlock(filter_);
    const QSignalBlocker projectBlock(project_);
    filter_->clear();
    project_->setChecked(false);
    focus_ = index;
    refresh();
}

void ProfileResults::openSource() {
    if (focus_ >= 0 && !report_.functions[focus_].path.isEmpty()) {
        const auto& node = report_.functions[focus_];
        emit sourceRequested(node.path, node.line);
    }
}

}  // namespace je
