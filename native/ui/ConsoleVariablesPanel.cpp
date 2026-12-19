#include "ui/ConsoleVariablesPanel.h"

#include "ui/UiMetrics.h"

#include <QHeaderView>
#include <QScrollBar>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

enum Column { kNameColumn, kTypeColumn, kValueColumn };
constexpr int kNameRole = Qt::UserRole + 1;
constexpr int kIndexRole = Qt::UserRole + 2;
constexpr int kPlaceholderRole = Qt::UserRole + 3;
constexpr int kRequestedRole = Qt::UserRole + 4;
constexpr int kNameWidth = 120;
constexpr int kTypeWidth = 90;
// 名稱可以是任何字串（globals()["a/b"] = 1），所以用控制字元分隔路徑 / A name may be any string
// (globals()["a/b"] = 1), so a control character separates the path.
constexpr QChar kKeySeparator = u'\x1f';

QString typeText(const ConsoleVariable& variable) {
    // 和 PyCharm 一樣把容器的長度放在型別旁 / As in PyCharm, a container's length sits beside its type.
    return variable.count >= 0 ? QStringLiteral("%1: %2").arg(variable.type).arg(variable.count) : variable.type;
}

}  // namespace

ConsoleVariablesPanel::ConsoleVariablesPanel(QWidget* parent) : QWidget(parent), tree_(new QTreeWidget(this)) {
    tree_->setObjectName(QStringLiteral("consoleVariables"));
    tree_->setHeaderLabels({tr("Name"), tr("Type"), tr("Value")});
    tree_->setUniformRowHeights(true);
    tree_->header()->setStretchLastSection(true);
    // 欄寬跟著介面字型縮放 / Column widths follow the UI font.
    tree_->setColumnWidth(kNameColumn, scaled(kNameWidth));
    tree_->setColumnWidth(kTypeColumn, scaled(kTypeWidth));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tree_);
    connect(tree_, &QTreeWidget::itemExpanded, this, &ConsoleVariablesPanel::onExpanded);
    connect(tree_, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* item) { expanded_.remove(pathKey(pathOf(item))); });
}

void ConsoleVariablesPanel::setRequester(Requester requester) {
    requester_ = std::move(requester);
}

void ConsoleVariablesPanel::showSnapshot(const ConsoleSnapshot& snapshot) {
    ++generation_;
    pending_.clear();
    // 每個敘述後都會重建；捲動位置留著，使用者看的地方才不會跳走 / Rebuilt after every statement; the scroll
    // position is kept so the place being read does not jump away.
    const int scroll = tree_->verticalScrollBar()->value();
    tree_->clear();
    QList<QTreeWidgetItem*> rows;
    rows.reserve(snapshot.variables.size());
    for (const ConsoleVariable& variable : snapshot.variables) {
        rows.append(addRow(nullptr, variable, 0));
    }
    if (snapshot.truncated) {
        addNote(nullptr, tr("More variables are not shown"));
    }
    expandRemembered(rows);
    tree_->verticalScrollBar()->setValue(scroll);
}

void ConsoleVariablesPanel::showChildren(const ConsoleChildren& children) {
    const auto sent = pending_.constFind(children.id);
    if (sent == pending_.cend()) {
        return;
    }
    const bool current = sent.value() == generation_;
    pending_.remove(children.id);
    QTreeWidgetItem* item = current ? findItem(children.path) : nullptr;
    if (item == nullptr) {
        return;
    }
    qDeleteAll(item->takeChildren());
    if (!children.error.isEmpty()) {
        addNote(item, children.error);
        return;
    }
    QList<QTreeWidgetItem*> rows;
    for (qsizetype index = 0; index < children.children.size(); ++index) {
        rows.append(addRow(item, children.children.at(index), static_cast<int>(index)));
    }
    if (children.truncated) {
        addNote(item, tr("More items are not shown"));
    }
    expandRemembered(rows);
}

void ConsoleVariablesPanel::clear() {
    ++generation_;
    pending_.clear();
    tree_->clear();
}

QTreeWidgetItem* ConsoleVariablesPanel::addRow(QTreeWidgetItem* parent, const ConsoleVariable& variable, int index) {
    auto* item = parent != nullptr ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree_);
    item->setText(kNameColumn, variable.name);
    item->setText(kTypeColumn, typeText(variable));
    item->setText(kValueColumn, variable.value);
    item->setToolTip(kNameColumn, variable.name);
    item->setToolTip(kValueColumn, variable.value);
    if (parent == nullptr) {
        item->setData(kNameColumn, kNameRole, variable.name);
    } else {
        item->setData(kNameColumn, kIndexRole, index);
    }
    if (variable.expandable) {
        // 先放一個「載入中」子項，展開箭頭才會出現；真正的子項展開時才要 / A "Loading" child makes the expand
        // arrow appear; the real children are fetched on expansion.
        auto* placeholder = new QTreeWidgetItem(item, QStringList{tr("Loading…")});
        placeholder->setData(kNameColumn, kPlaceholderRole, true);
        placeholder->setFlags(Qt::NoItemFlags);
    }
    return item;
}

void ConsoleVariablesPanel::addNote(QTreeWidgetItem* parent, const QString& text) {
    auto* note = parent != nullptr ? new QTreeWidgetItem(parent, QStringList{text}) : new QTreeWidgetItem(tree_, QStringList{text});
    note->setFlags(Qt::NoItemFlags);
    note->setToolTip(kNameColumn, text);
}

void ConsoleVariablesPanel::onExpanded(QTreeWidgetItem* item) {
    const ConsoleVariablePath path = pathOf(item);
    expanded_.insert(pathKey(path));
    const QTreeWidgetItem* first = item->child(0);
    const bool waiting = first != nullptr && first->data(kNameColumn, kPlaceholderRole).toBool();
    if (!requester_ || !waiting || item->data(kNameColumn, kRequestedRole).toBool()) {
        return;
    }
    item->setData(kNameColumn, kRequestedRole, true);
    if (const qint64 id = requester_(path); id >= 0) {
        pending_.insert(id, generation_);
    }
}

void ConsoleVariablesPanel::expandRemembered(const QList<QTreeWidgetItem*>& rows) {
    for (QTreeWidgetItem* row : rows) {
        if (row->childCount() > 0 && expanded_.contains(pathKey(pathOf(row)))) {
            row->setExpanded(true);
        }
    }
}

QTreeWidgetItem* ConsoleVariablesPanel::findItem(const ConsoleVariablePath& path) const {
    QTreeWidgetItem* found = nullptr;
    for (int row = 0; row < tree_->topLevelItemCount() && found == nullptr; ++row) {
        QTreeWidgetItem* candidate = tree_->topLevelItem(row);
        if (candidate->data(kNameColumn, kNameRole).toString() == path.name) {
            found = candidate;
        }
    }
    for (const int index : path.indexes) {
        QTreeWidgetItem* next = nullptr;
        for (int row = 0; found != nullptr && row < found->childCount() && next == nullptr; ++row) {
            const QVariant stored = found->child(row)->data(kNameColumn, kIndexRole);
            if (stored.isValid() && stored.toInt() == index) {
                next = found->child(row);
            }
        }
        found = next;
    }
    return found;
}

ConsoleVariablePath ConsoleVariablesPanel::pathOf(const QTreeWidgetItem* item) {
    ConsoleVariablePath path;
    const QTreeWidgetItem* current = item;
    while (current->parent() != nullptr) {
        path.indexes.prepend(current->data(kNameColumn, kIndexRole).toInt());
        current = current->parent();
    }
    path.name = current->data(kNameColumn, kNameRole).toString();
    return path;
}

QString ConsoleVariablesPanel::pathKey(const ConsoleVariablePath& path) {
    QStringList parts{path.name};
    for (const int index : path.indexes) {
        parts.append(QString::number(index));
    }
    return parts.join(kKeySeparator);
}

}  // namespace je
