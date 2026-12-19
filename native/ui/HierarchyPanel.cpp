#include "ui/HierarchyPanel.h"
#include "ui/ItemViewKeys.h"

#include "ui/UiMetrics.h"

#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPointer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kNodeRole = Qt::UserRole + 1;
constexpr int kLoadedRole = Qt::UserRole + 2;
// 以 16 像素行高設計的工具列邊距 / Toolbar margins designed at a 16-pixel line height.
constexpr int kBarDesignMarginX = 4;
constexpr int kBarDesignMarginY = 2;

}  // namespace

HierarchyPanel::HierarchyPanel(QWidget* parent)
    : QWidget(parent), title_(new QLabel(this)), direction_(new QToolButton(this)), tree_(new QTreeWidget(this)) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(scaled(kBarDesignMarginX), scaled(kBarDesignMarginY), scaled(kBarDesignMarginX),
                            scaled(kBarDesignMarginY));
    bar->addWidget(title_, 1);
    bar->addWidget(direction_);
    direction_->setAutoRaise(true);
    tree_->setHeaderHidden(true);
    tree_->setColumnCount(1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(tree_, 1);
    connect(tree_, &QTreeWidget::itemExpanded, this, &HierarchyPanel::expandNode);
    activateOnReturn(tree_);
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const QVariantList node = item->data(0, kNodeRole).toList();
        emit locationActivated(node.value(1).toString(), node.value(2).toInt(), node.value(3).toInt());
    });
    connect(direction_, &QToolButton::clicked, this, [this] {
        reverse_ = !reverse_;
        rebuild();
    });
}

void HierarchyPanel::showRoot(const QString& title, const QString& forwardLabel, const QString& reverseLabel,
                              const HierarchyNode& root, Fetch fetch) {
    title_->setText(title);
    forwardLabel_ = forwardLabel;
    reverseLabel_ = reverseLabel;
    root_ = root;
    fetch_ = std::move(fetch);
    reverse_ = false;
    rebuild();
}

void HierarchyPanel::rebuild() {
    direction_->setText(reverse_ ? reverseLabel_ : forwardLabel_);
    direction_->setToolTip(tr("Switch to %1").arg(reverse_ ? forwardLabel_ : reverseLabel_));
    ++generation_;
    tree_->clear();
    QTreeWidgetItem* root = addNode(nullptr, root_);
    root->setExpanded(true);
}

QTreeWidgetItem* HierarchyPanel::addNode(QTreeWidgetItem* parent, const HierarchyNode& node) {
    auto* item = parent != nullptr ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree_);
    const QString where = QStringLiteral("%1:%2").arg(QFileInfo(node.path).fileName()).arg(node.line + 1);
    item->setText(0, node.detail.isEmpty() ? QStringLiteral("%1    %2").arg(node.name, where)
                                           : QStringLiteral("%1  %2    %3").arg(node.name, node.detail, where));
    item->setToolTip(0, QDir::toNativeSeparators(node.path));
    item->setData(0, kNodeRole, QVariantList{QVariant(node.item), node.path, node.line, node.column});
    // 還沒問過的節點先顯示展開箭頭 / Unasked nodes show an expand arrow.
    item->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    return item;
}

void HierarchyPanel::expandNode(QTreeWidgetItem* item) {
    if (item->data(0, kLoadedRole).toBool() || !fetch_) {
        return;
    }
    item->setData(0, kLoadedRole, true);
    const QJsonObject serverItem = item->data(0, kNodeRole).toList().value(0).toJsonObject();
    const QPointer<HierarchyPanel> self = this;
    const int generation = generation_;
    fetch_(serverItem, reverse_, [self, item, generation](const QList<HierarchyNode>& children) {
        // 樹在等待時被重建過，item 已經不在了：丟掉這個結果
        // The tree was rebuilt while waiting, so item is gone: drop the result.
        if (self == nullptr || self->generation_ != generation) {
            return;
        }
        if (children.isEmpty()) {
            item->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicator);
        }
        for (const HierarchyNode& child : children) {
            self->addNode(item, child);
        }
    });
}

}  // namespace je
