#include "ui/LocationsPanel.h"
#include "ui/ItemViewKeys.h"

#include "ui/UiMetrics.h"

#include <QAction>
#include <QDir>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kIndexRole = Qt::UserRole + 1;
constexpr int kMaxPreview = 204;
constexpr int kExpandLimit = 50;
constexpr int kBatchSize = 128;
// 以 16 像素行高設計的邊距 / A margin designed at a 16-pixel line height.
constexpr int kDesignMargin = 4;

}  // namespace

LocationsPanel::LocationsPanel(QWidget* parent)
    : QWidget(parent), header_(new QHBoxLayout), title_(new QLabel(this)), tree_(new QTreeWidget(this)), render_(new QTimer(this)) {
    title_->setTextFormat(Qt::PlainText);
    render_->setSingleShot(true);
    connect(render_, &QTimer::timeout, this, &LocationsPanel::renderBatch);
    auto* layout = new QVBoxLayout(this);
    const int margin = scaled(kDesignMargin);
    layout->setContentsMargins(margin, margin, margin, margin);
    header_->addWidget(title_, 1);
    layout->addLayout(header_);
    layout->addWidget(tree_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    setFocusProxy(tree_);
    activateOnReturn(tree_);
    connect(tree_, &QTreeWidget::itemActivated, this, &LocationsPanel::onItemActivated);
}

void LocationsPanel::enableUsageTools() {
    if (!shortcuts_.isEmpty()) {
        return;
    }
    const auto menuButton = [this](const QString& title) {
        auto* button = new QToolButton(this);
        button->setText(title);
        button->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(button);
        button->setMenu(menu);
        header_->addWidget(button);
        return menu;
    };
    auto* filters = menuButton(tr("Filter"));
    auto* groups = menuButton(tr("Group By"));
    const auto toggle = [this](QMenu* menu, const QString& label, QKeyCombination key, bool* flag) {
        auto* action = menu->addAction(label + u'\t' + QKeySequence(key).toString(QKeySequence::NativeText));
        action->setCheckable(true);
        action->setChecked(*flag);
        shortcuts_.insert(key.toCombined(), action);
        connect(action, &QAction::toggled, this, [this, flag](bool checked) {
            *flag = checked;
            rerender();
        });
    };
    toggle(filters, tr("Imports"), Qt::CTRL | Qt::Key_I, &imports_);
    toggle(filters, tr("Read access"), Qt::CTRL | Qt::Key_R, &reads_);
    toggle(filters, tr("Write access"), Qt::CTRL | Qt::Key_W, &writes_);
    toggle(groups, tr("Directory structure"), Qt::CTRL | Qt::ALT | Qt::Key_D, &directories_);
    toggle(groups, tr("File structure"), Qt::CTRL | Qt::ALT | Qt::Key_F, &structure_);
    toggle(groups, tr("Module"), Qt::CTRL | Qt::ALT | Qt::Key_M, &modules_);
    toggle(groups, tr("Flatten modules"), Qt::CTRL | Qt::ALT | Qt::Key_O, &flatten_);
    toggle(groups, tr("Usage type"), Qt::CTRL | Qt::ALT | Qt::Key_T, &types_);
    filters->addSeparator();
    const auto include = [this, filters](bool exclude, const QString& label, Qt::Key key) {
        auto* action = filters->addAction(label + u'\t' + QKeySequence(key).toString(QKeySequence::NativeText));
        connect(action, &QAction::triggered, this, [this, exclude] {
            for (auto* item : tree_->selectedItems()) {
                setExcluded(item, exclude);
            }
        });
        shortcuts_.insert(QKeyCombination(key).toCombined(), action);
    };
    include(true, tr("Exclude selected usages"), Qt::Key_Delete);
    include(false, tr("Include selected usages"), Qt::Key_Insert);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->installEventFilter(this);
}

bool LocationsPanel::eventFilter(QObject* watched, QEvent* event) {
    // 僅結果樹取得焦點時攔截編輯器共用的快捷鍵。
    // Reserve shared editor shortcuts only while the results tree has focus.
    if (watched == tree_ && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        const int key = static_cast<QKeyEvent*>(event)->keyCombination().toCombined();
        if (QAction* action = shortcuts_.value(key)) {
            event->accept();
            if (event->type() == QEvent::KeyPress) {
                action->trigger();
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void LocationsPanel::clear() {
    pending_.clear();
    caption_.clear();
    excluded_.clear();
    rerender();
}

void LocationsPanel::setLocations(const QString& title, const QList<LocationItem>& items, const QString& root) {
    excluded_.clear();
    caption_ = title;
    pending_ = items;
    root_ = root;
    rerender();
}

void LocationsPanel::rerender() {
    render_->stop();
    groups_.clear();
    next_ = 0;
    shown_ = 0;
    tree_->clear();
    title_->setVisible(!caption_.isEmpty());
    renderBatch();
}

bool LocationsPanel::visible(UsageKind kind) const {
    switch (kind) {
    case UsageKind::Import: return imports_;
    case UsageKind::Write:
    case UsageKind::Declaration: return writes_;
    case UsageKind::Read: return reads_;
    case UsageKind::ReadWrite: return reads_ || writes_;
    default: return true;
    }
}

QTreeWidgetItem* LocationsPanel::groupFor(const LocationItem& item) {
    QTreeWidgetItem* parent = tree_->invisibleRootItem();
    QString identity;
    const auto nest = [&](const QString& label, const QString& key) {
        identity += QChar::Null;
        identity += key;
        auto*& group = groups_[identity];
        if (!group) {
            group = new QTreeWidgetItem(parent, {label});
        }
        parent = group;
    };
    if (types_) {
        switch (item.kind) {
        case UsageKind::Read: nest(tr("Read access"), "R"); break;
        case UsageKind::Write: nest(tr("Write access"), "W"); break;
        case UsageKind::ReadWrite: nest(tr("Read and write"), "RW"); break;
        case UsageKind::Import: nest(tr("Imports"), "I"); break;
        case UsageKind::Declaration: nest(tr("Declaration"), "D"); break;
        default: nest(tr("Other"), "?"); break;
        }
    }
    QString shown = root_.isEmpty() ? item.path : QDir(root_).relativeFilePath(item.path);
    if ((directories_ || modules_) && !QDir::isAbsolutePath(shown) && !shown.startsWith("../")) {
        QStringList components = shown.split(u'/', Qt::SkipEmptyParts);
        if (!components.isEmpty()) {
            shown = components.takeLast();
        }
        if (modules_ && !components.isEmpty()) {
            const QString module = flatten_ ? components.join(u'.') : components.takeFirst();
            nest(module, module);
            if (flatten_) {
                components.clear();
            }
        }
        if (directories_) {
            for (const auto& component : std::as_const(components)) {
                nest(component, component);
            }
        } else if (!components.isEmpty()) {
            shown.prepend(components.join(u'/') + u'/');
        }
    }
    nest(shown, item.path);
    parent->setToolTip(0, item.path);
    if (structure_ && !item.container.isEmpty()) {
        nest(item.container, item.container);
    }
    return parent;
}

void LocationsPanel::renderBatch() {
    const qsizetype end = qMin(next_ + kBatchSize, pending_.size());
    while (next_ < end) {
        const auto index = static_cast<int>(next_++);
        const auto& item = pending_.at(index);
        if (!visible(item.kind)) {
            continue;
        }
        const QString text = QStringLiteral("%1:  %2").arg(item.line + 1).arg(item.preview.trimmed().left(kMaxPreview));
        auto* child = new QTreeWidgetItem(groupFor(item), {text});
        child->setData(0, kIndexRole, index);
        if (excluded_.contains(index)) {
            setExcluded(child, true);
        }
        ++shown_;
    }
    title_->setText(tr("%1 — %n result(s)", nullptr, shown_).arg(caption_));
    if (next_ < pending_.size()) {
        render_->start(0);
        return;
    }
    if (groups_.size() <= kExpandLimit) {
        for (auto* item : std::as_const(groups_)) {
            item->setExpanded(true);
        }
    }
    groups_.clear();
}

void LocationsPanel::setExcluded(QTreeWidgetItem* item, bool excluded) {
    const auto row = item->data(0, kIndexRole);
    if (row.isValid()) {
        if (excluded) {
            excluded_.insert(row.toInt());
        } else {
            excluded_.remove(row.toInt());
        }
        QFont font = item->font(0);
        font.setStrikeOut(excluded);
        item->setFont(0, font);
        return;
    }
    for (int i = 0; i < item->childCount(); ++i) {
        setExcluded(item->child(i), excluded);
    }
}

void LocationsPanel::onItemActivated(QTreeWidgetItem* item) {
    if (!item || !item->data(0, kIndexRole).isValid()) {
        return;
    }
    const int index = item->data(0, kIndexRole).toInt();
    if (index >= 0 && index < pending_.size() && !excluded_.contains(index)) {
        const auto location = pending_.at(index);
        emit locationActivated(location.path, location.line, location.column);
    }
}

}  // namespace je
