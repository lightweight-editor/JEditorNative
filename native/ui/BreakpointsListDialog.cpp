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
#include <QInputDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kLineRole = Qt::UserRole + 2;
/// 函式中斷點的名稱；行中斷點沒有這個值 / A function breakpoint's name; line breakpoints have none.
constexpr int kFunctionRole = Qt::UserRole + 3;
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
    auto* add = new QPushButton(tr("Add Function…"), this);
    add->setToolTip(tr("Stop whenever a Python function with this name is called"));
    auto* edit = new QPushButton(tr("Edit…"), this);
    auto* remove = new QPushButton(tr("Remove"), this);
    auto* removeAll = new QPushButton(tr("Remove All"), this);
    auto* row = new QHBoxLayout;
    row->addWidget(mute);
    row->addStretch(1);
    for (QPushButton* button : {add, edit, remove, removeAll}) {
        row->addWidget(button);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tree_, 1);
    layout->addLayout(row);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(mute, &QCheckBox::toggled, store_, &BreakpointStore::setMuted);
    connect(add, &QPushButton::clicked, this, &BreakpointsListDialog::addFunction);
    connect(edit, &QPushButton::clicked, this, &BreakpointsListDialog::editCurrent);
    connect(remove, &QPushButton::clicked, this, &BreakpointsListDialog::removeCurrent);
    connect(removeAll, &QPushButton::clicked, this, [this] {
        for (const QString& path : store_->paths()) {
            store_->setLines(path, {});
        }
        for (const QString& name : store_->functions().keys()) {
            store_->removeFunction(name);
        }
        populate();
    });
    activateOnReturn(tree_);
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        if (const QString path = item->data(0, kPathRole).toString(); !path.isEmpty()) {
            emit locationActivated(path, item->data(0, kLineRole).toInt());
        }
    });
    // 勾選方塊就是啟用／停用 / The check box enables or disables the breakpoint.
    connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
        if (updating_) {
            return;
        }
        if (const QString name = item->data(0, kFunctionRole).toString(); !name.isEmpty()) {
            BreakpointOptions options = store_->functions().value(name);
            options.enabled = item->checkState(0) == Qt::Checked;
            store_->setFunction(name, options);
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
    const QMap<QString, BreakpointOptions> functions = store_->functions();
    for (auto it = functions.cbegin(); it != functions.cend(); ++it) {
        auto* item = new QTreeWidgetItem(tree_, {it.key() + QStringLiteral("()"), describe(it.value())});
        item->setData(0, kFunctionRole, it.key());
        item->setCheckState(0, it->enabled ? Qt::Checked : Qt::Unchecked);
    }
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

void BreakpointsListDialog::addFunction() {
    static const QRegularExpression identifier(QStringLiteral("^[^\\W\\d]\\w*$"), QRegularExpression::UseUnicodePropertiesOption);
    const QString name = QInputDialog::getText(this, tr("Add Function Breakpoint"),
                                               tr("Function name, without its class or module:")).trimmed();
    if (identifier.match(name).hasMatch() && !store_->functions().contains(name)) {
        store_->setFunction(name);
        populate();
    }
}

void BreakpointsListDialog::editCurrent() {
    QTreeWidgetItem* item = tree_->currentItem();
    if (item == nullptr) {
        return;
    }
    if (const QString name = item->data(0, kFunctionRole).toString(); !name.isEmpty()) {
        BreakpointDialog dialog(item->text(0), store_->functions().value(name), this, BreakpointDialog::Kind::Function);
        if (dialog.exec() == QDialog::Accepted) {
            store_->setFunction(name, dialog.options());
            populate();
        }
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
        if (const QString name = item->data(0, kFunctionRole).toString(); !name.isEmpty()) {
            store_->removeFunction(name);
            populate();
            return;
        }
        store_->toggle(item->data(0, kPathRole).toString(), item->data(0, kLineRole).toInt());
        populate();
    }
}

}  // namespace je
