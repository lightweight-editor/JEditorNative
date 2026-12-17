#include "ui/LocationsPanel.h"

#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kLineRole = Qt::UserRole + 2;
constexpr int kColumnRole = Qt::UserRole + 3;
constexpr int kMaxPreview = 200;
constexpr int kExpandLimit = 50;

}  // namespace

LocationsPanel::LocationsPanel(QWidget* parent) : QWidget(parent), title_(new QLabel(this)), tree_(new QTreeWidget(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->addWidget(title_);
    layout->addWidget(tree_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    connect(tree_, &QTreeWidget::itemActivated, this, &LocationsPanel::onItemActivated);
}

void LocationsPanel::clear() {
    title_->clear();
    tree_->clear();
}

void LocationsPanel::setLocations(const QString& title, const QList<LocationItem>& items, const QString& root) {
    tree_->clear();
    title_->setText(tr("%1 — %n result(s)", nullptr, static_cast<int>(items.size())).arg(title));
    const QDir rootDir(root);
    QHash<QString, QTreeWidgetItem*> files;
    for (const LocationItem& item : items) {
        QTreeWidgetItem* fileItem = files.value(item.path);
        if (fileItem == nullptr) {
            const QString shown = root.isEmpty() ? item.path : rootDir.relativeFilePath(item.path);
            fileItem = new QTreeWidgetItem(tree_, {shown});
            fileItem->setToolTip(0, item.path);
            files.insert(item.path, fileItem);
        }
        const QString text = QStringLiteral("%1:  %2").arg(item.line + 1).arg(item.preview.trimmed().left(kMaxPreview));
        auto* child = new QTreeWidgetItem(fileItem, {text});
        child->setData(0, kPathRole, item.path);
        child->setData(0, kLineRole, item.line);
        child->setData(0, kColumnRole, item.column);
    }
    if (files.size() <= kExpandLimit) {
        tree_->expandAll();
    }
}

void LocationsPanel::onItemActivated(QTreeWidgetItem* item) {
    if (item == nullptr || item->data(0, kPathRole).isNull()) {
        return;
    }
    emit locationActivated(item->data(0, kPathRole).toString(), item->data(0, kLineRole).toInt(),
                           item->data(0, kColumnRole).toInt());
}

}  // namespace je
