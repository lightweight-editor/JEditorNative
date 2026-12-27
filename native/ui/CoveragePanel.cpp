#include "ui/CoveragePanel.h"
#include "ui/ItemViewKeys.h"

#include "ui/UiMetrics.h"

#include <QAbstractItemModel>
#include <QComboBox>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QSignalBlocker>
#include <QTreeView>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kColumns = 3;
constexpr int kNameColumnWidth = 360;
constexpr int kRecentLimit = 4;
constexpr int kExpandAllLimit = 500;

QString percentText(int covered, int total) {
    const double percent = coveragePercent(covered, total);
    return percent < 0 ? QStringLiteral("—") : QStringLiteral("%1% (%2/%3)").arg(qRound(percent)).arg(covered).arg(total);
}

}  // namespace

class CoverageTreeModel final : public QAbstractItemModel {
public:
    using QAbstractItemModel::QAbstractItemModel;

    void replace(CoverageSnapshot report) {
        beginResetModel();
        report_ = std::move(report);
        endResetModel();
    }

    const CoverageSnapshot& report() const { return report_; }

    int columnCount(const QModelIndex& = {}) const override { return kColumns; }

    int rowCount(const QModelIndex& parent = {}) const override {
        if (report_.nodes.isEmpty() || parent.column() > 0) {
            return 0;
        }
        return static_cast<int>(report_.nodes.at(id(parent)).children.size());
    }

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override {
        if (!hasIndex(row, column, parent)) {
            return {};
        }
        const int child = report_.nodes.at(id(parent)).children.at(row);
        return createIndex(row, column, static_cast<quintptr>(child));
    }

    QModelIndex parent(const QModelIndex& index) const override {
        if (!index.isValid()) {
            return {};
        }
        const int parentId = report_.nodes.at(id(index)).parent;
        if (!parentId) {
            return {};
        }
        return createIndex(report_.nodes.at(parentId).position, 0, static_cast<quintptr>(parentId));
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (role != Qt::DisplayRole || orientation != Qt::Horizontal) {
            return {};
        }
        const QStringList headers{CoveragePanel::tr("Element"), CoveragePanel::tr("Statements"), CoveragePanel::tr("Branches")};
        return headers.value(section);
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid()) {
            return {};
        }
        const auto& row = report_.nodes.at(id(index)).row;
        if (role == Qt::ToolTipRole || (role == Qt::UserRole && !row.directory)) {
            return QDir::cleanPath(QDir(report_.root).filePath(row.path));
        }
        if (role != Qt::DisplayRole) {
            return {};
        }
        switch (index.column()) {
        case 0:
            return row.path.section(u'/', -1);
        case 1:
            return percentText(row.coveredStatements, row.statements);
        default:
            return percentText(row.coveredBranches, row.branches);
        }
    }

private:
    static int id(const QModelIndex& index) {
        return index.isValid() ? static_cast<int>(index.internalId()) : 0;
    }

    CoverageSnapshot report_;
};

CoveragePanel::CoveragePanel(QWidget* parent)
    : QWidget(parent), configs_(new QComboBox(this)), summary_(new QLabel(this)),
      tree_(new QTreeView(this)), model_(new CoverageTreeModel(this)) {
    tree_->setModel(model_);
    tree_->setColumnWidth(0, scaled(kNameColumnWidth));
    tree_->setUniformRowHeights(true);
    tree_->header()->setStretchLastSection(true);
    summary_->setTextFormat(Qt::PlainText);
    summary_->setWordWrap(true);
    configs_->setAccessibleName(tr("Coverage configuration"));
    auto* bar = new QHBoxLayout;
    bar->addWidget(configs_);
    bar->addWidget(summary_, 1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(bar);
    layout->addWidget(tree_, 1);
    activateOnReturn(tree_);
    connect(tree_, &QTreeView::activated, this, [this](const QModelIndex& index) {
        const QString path = index.data(Qt::UserRole).toString();
        if (!path.isEmpty()) {
            emit fileActivated(path);
        }
    });
    connect(configs_, &QComboBox::currentTextChanged, this, &CoveragePanel::selectReport);
    clear();
}

const QHash<QString, QList<CoverageMark>>& CoveragePanel::marks() const {
    return model_->report().marks;
}

QDateTime CoveragePanel::measured() const {
    return model_->report().measured;
}

const CoverageSnapshot* CoveragePanel::caseReport(const CaseCoverage& source) const {
    for (const auto& report : reports_) {
        if (report.source == source && report.forCase(source.node, source.tree, source.config)) {
            return &report;
        }
    }
    return nullptr;
}

void CoveragePanel::clear() {
    cancelRuns();
    reports_.clear();
    {
        const QSignalBlocker blocker(configs_);
        configs_->clear();
    }
    configs_->hide();
    model_->replace({});
    summary_->setText(tr("Run a configuration with coverage (Run › Run with Coverage) to see results here."));
    emit selectionChanged();
}

void CoveragePanel::publish(const QString& name, CoverageSnapshot snapshot) {
    {
        const QSignalBlocker blocker(configs_);
        const int index = configs_->findText(name);
        if (index >= 0) {
            configs_->removeItem(index);
        }
        while (configs_->count() >= kRecentLimit) {
            const int last = configs_->count() - 1;
            reports_.remove(configs_->itemText(last));
            configs_->removeItem(last);
        }
        reports_.insert(name, std::move(snapshot));
        configs_->insertItem(0, name);
        configs_->setCurrentIndex(0);
    }
    configs_->show();
    selectReport(name);
    emit reportReady();
}

void CoveragePanel::selectReport(const QString& name) {
    const auto it = reports_.constFind(name);
    if (it == reports_.cend()) {
        return;
    }
    const auto& totals = it->nodes.first().row;
    auto text = tr("%1: statements %2, branches %3")
                    .arg(name, percentText(totals.coveredStatements, totals.statements),
                         percentText(totals.coveredBranches, totals.branches));
    if (it->limited) {
        text += tr(" · Some line markers are hidden");
    }
    if (it->source.run) {
        text += QStringLiteral(" · #%1 · %2 · %3 · %4").arg(it->source.run)
                    .arg(it->source.node, it->source.config, it->source.tree);
    }
    summary_->setText(text);
    model_->replace(*it);
    if (it->nodes.size() < kExpandAllLimit) {
        tree_->expandAll();
    } else {
        tree_->collapseAll();
    }
    emit selectionChanged();
}

}  // namespace je
