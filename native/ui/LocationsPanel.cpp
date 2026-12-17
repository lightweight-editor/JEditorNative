#include "ui/LocationsPanel.h"

#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kLineRole = Qt::UserRole + 2;
constexpr int kColumnRole = Qt::UserRole + 3;
constexpr int kMaxPreview = 200;
constexpr int kExpandLimit = 50;
constexpr int kBatchSize = 128;

}  // namespace

LocationsPanel::LocationsPanel(QWidget* parent)
    : QWidget(parent), title_(new QLabel(this)), tree_(new QTreeWidget(this)), render_(new QTimer(this)) {
    title_->setTextFormat(Qt::PlainText);
    render_->setSingleShot(true);
    connect(render_, &QTimer::timeout, this, &LocationsPanel::renderBatch);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->addWidget(title_);
    layout->addWidget(tree_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    connect(tree_, &QTreeWidget::itemActivated, this, &LocationsPanel::onItemActivated);
}

void LocationsPanel::clear() {
    render_->stop();
    pending_.clear();
    files_.clear();
    next_ = 0;
    title_->clear();
    tree_->clear();
}

void LocationsPanel::setLocations(const QString& title, const QList<LocationItem>& items, const QString& root) {
    clear();
    title_->setVisible(!title.isEmpty());
    title_->setText(tr("%1 — %n result(s)", nullptr, static_cast<int>(items.size())).arg(title));
    pending_ = items;
    root_ = root;
    renderBatch();
}

void LocationsPanel::renderBatch() {
    // 先顯示第一批，讓輸入和繪圖事件穿插在後續批次之間。
    // Show the first results immediately and yield to input and paint events between subsequent batches.
    const QDir rootDir(root_);
    const qsizetype end = qMin(next_ + kBatchSize, pending_.size());
    while (next_ < end) {
        const auto& item = pending_.at(next_++);
        QTreeWidgetItem* fileItem = files_.value(item.path);
        if (!fileItem) {
            const QString shown = root_.isEmpty() ? item.path : rootDir.relativeFilePath(item.path);
            fileItem = new QTreeWidgetItem(tree_, {shown});
            fileItem->setToolTip(0, item.path);
            files_.insert(item.path, fileItem);
        }
        const QString text = QStringLiteral("%1:  %2").arg(item.line + 1).arg(item.preview.trimmed().left(kMaxPreview));
        auto* child = new QTreeWidgetItem(fileItem, {text});
        child->setData(0, kPathRole, item.path);
        child->setData(0, kLineRole, item.line);
        child->setData(0, kColumnRole, item.column);
    }
    if (next_ < pending_.size()) {
        render_->start(0);
        return;
    }
    if (files_.size() <= kExpandLimit) {
        for (auto* item : std::as_const(files_)) {
            item->setExpanded(true);
        }
    }
    files_.clear();
    pending_.clear();
}

void LocationsPanel::onItemActivated(QTreeWidgetItem* item) {
    if (item == nullptr || item->data(0, kPathRole).isNull()) {
        return;
    }
    emit locationActivated(item->data(0, kPathRole).toString(), item->data(0, kLineRole).toInt(),
                           item->data(0, kColumnRole).toInt());
}

}  // namespace je
