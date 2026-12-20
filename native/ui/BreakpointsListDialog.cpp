#include "ui/BreakpointsListDialog.h"
#include "ui/ItemViewKeys.h"

#include "core/BreakpointStore.h"
#include "ui/BreakpointDialog.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kLineRole = Qt::UserRole + 2;
constexpr int kDialogWidth = 640;
constexpr int kDialogHeight = 380;

QString describe(const BreakpointOptions& options) {
    QStringList parts;
    if (!options.condition.isEmpty()) {
        parts.append(QStringLiteral("if %1").arg(options.condition));
    }
    if (!options.hitCondition.isEmpty()) {
        parts.append(QStringLiteral("hits %1").arg(options.hitCondition));
    }
    if (!options.logMessage.isEmpty()) {
        parts.append(QStringLiteral("log \"%1\"").arg(options.logMessage));
    }
    if (options.temporary) {
        parts.append(QStringLiteral("temporary"));
    }
    return parts.join(QStringLiteral(", "));
}

}  // namespace

BreakpointsListDialog::BreakpointsListDialog(BreakpointStore* store, QWidget* parent)
    : QDialog(parent), store_(store), tree_(new QTreeWidget(this)) {
    setWindowTitle(tr("Breakpoints"));
    resize(scaled(kDialogWidth), scaled(kDialogHeight));
    tree_->setHeaderLabels({tr("Breakpoint"), tr("Options")});
    tree_->setRootIsDecorated(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    auto* mute = new QCheckBox(tr("Mute breakpoints"), this);
    mute->setChecked(store_->isMuted());
    auto* edit = new QPushButton(tr("Edit…"), this);
    auto* remove = new QPushButton(tr("Remove"), this);
    auto* removeAll = new QPushButton(tr("Remove All"), this);
    auto* row = new QHBoxLayout;
    row->addWidget(mute);
    row->addStretch(1);
    for (QPushButton* button : {edit, remove, removeAll}) {
        row->addWidget(button);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tree_, 1);
    layout->addLayout(row);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(mute, &QCheckBox::toggled, store_, &BreakpointStore::setMuted);
    connect(edit, &QPushButton::clicked, this, &BreakpointsListDialog::editCurrent);
    connect(remove, &QPushButton::clicked, this, &BreakpointsListDialog::removeCurrent);
    connect(removeAll, &QPushButton::clicked, this, [this] {
        for (const QString& path : store_->paths()) {
            store_->setLines(path, {});
        }
        populate();
    });
    activateOnReturn(tree_);
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        emit locationActivated(item->data(0, kPathRole).toString(), item->data(0, kLineRole).toInt());
    });
    // 勾選方塊就是啟用／停用 / The check box enables or disables the breakpoint.
    connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
        if (updating_) {
            return;
        }
        const QString path = item->data(0, kPathRole).toString();
        const int line = item->data(0, kLineRole).toInt();
        BreakpointOptions options = store_->options(path, line);
        options.enabled = item->checkState(0) == Qt::Checked;
        store_->setOptions(path, line, options);
    });
    populate();
}

void BreakpointsListDialog::populate() {
    updating_ = true;
    tree_->clear();
    for (const QString& path : store_->paths()) {
        for (const int line : store_->lines(path)) {
            const BreakpointOptions options = store_->options(path, line);
            auto* item = new QTreeWidgetItem(tree_, {QStringLiteral("%1:%2").arg(QFileInfo(path).fileName()).arg(line + 1),
                                                     describe(options)});
            item->setToolTip(0, path);
            item->setData(0, kPathRole, path);
            item->setData(0, kLineRole, line);
            item->setCheckState(0, options.enabled ? Qt::Checked : Qt::Unchecked);
        }
    }
    updating_ = false;
}

void BreakpointsListDialog::editCurrent() {
    QTreeWidgetItem* item = tree_->currentItem();
    if (item == nullptr) {
        return;
    }
    const QString path = item->data(0, kPathRole).toString();
    const int line = item->data(0, kLineRole).toInt();
    BreakpointDialog dialog(item->text(0), store_->options(path, line), this);
    if (dialog.exec() == QDialog::Accepted) {
        BreakpointOptions options = dialog.options();
        options.enabled = store_->options(path, line).enabled;
        store_->setOptions(path, line, options);
        populate();
    }
}

void BreakpointsListDialog::removeCurrent() {
    if (QTreeWidgetItem* item = tree_->currentItem()) {
        store_->toggle(item->data(0, kPathRole).toString(), item->data(0, kLineRole).toInt());
        populate();
    }
}

}  // namespace je
