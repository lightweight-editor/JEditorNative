#include "ui/CoveragePanel.h"

#include "ui/UiMetrics.h"

#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kNameColumn = 0;
constexpr int kStatementsColumn = 1;
constexpr int kBranchesColumn = 2;
constexpr int kNameColumnWidth = 360;

QString percentText(int covered, int total) {
    const double percent = coveragePercent(covered, total);
    return percent < 0 ? QStringLiteral("—") : QStringLiteral("%1% (%2/%3)").arg(qRound(percent)).arg(covered).arg(total);
}

}  // namespace

CoveragePanel::CoveragePanel(QWidget* parent) : QWidget(parent), summary_(new QLabel(this)), tree_(new QTreeWidget(this)) {
    tree_->setHeaderLabels({tr("Element"), tr("Statements"), tr("Branches")});
    tree_->setColumnWidth(kNameColumn, scaled(kNameColumnWidth));
    tree_->header()->setStretchLastSection(true);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(summary_);
    layout->addWidget(tree_, 1);
    summary_->setText(tr("Run a configuration with coverage (Run › Run with Coverage) to see results here."));
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const QString path = item->data(kNameColumn, kPathRole).toString();
        if (!path.isEmpty()) {
            emit fileActivated(path);
        }
    });
}

void CoveragePanel::clear() {
    tree_->clear();
    summary_->clear();
}

void CoveragePanel::setReport(const CoverageReport& report, const QString& root, const QString& title) {
    tree_->clear();
    root_ = root;
    summary_->setText(tr("%1: statements %2, branches %3")
                          .arg(title, percentText(report.coveredStatements, report.statements),
                               percentText(report.coveredBranches, report.branches)));
    // 列已依樹狀順序排好：用深度找出每一列的上層 / Rows already come in tree order: depth finds each parent.
    QList<QTreeWidgetItem*> parents;
    for (const CoverageRow& row : coverageTree(report, root)) {
        while (parents.size() > row.depth) {
            parents.removeLast();
        }
        auto* item = parents.isEmpty() ? new QTreeWidgetItem(tree_) : new QTreeWidgetItem(parents.last());
        item->setText(kNameColumn, row.path.section(u'/', -1));
        item->setText(kStatementsColumn, percentText(row.coveredStatements, row.statements));
        item->setText(kBranchesColumn, percentText(row.coveredBranches, row.branches));
        if (row.directory) {
            parents.append(item);
        } else {
            item->setData(kNameColumn, kPathRole, QDir(root).filePath(row.path));
        }
    }
    tree_->expandAll();
}

}  // namespace je
