#include "ui/InteractiveRebaseDialog.h"

#include "ui/Icons.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <utility>

namespace je {

namespace {

constexpr int kHashRole = Qt::UserRole;
constexpr int kActionRole = Qt::UserRole + 1;
constexpr int kActionColumn = 0;
constexpr int kSubjectColumn = 1;
constexpr int kAuthorColumn = 2;
constexpr int kHashColumn = 3;
constexpr int kColumnCount = 4;
constexpr int kWindowWidth = 760;
constexpr int kWindowHeight = 520;
constexpr int kListStretch = 3;
constexpr int kMessageStretch = 2;
constexpr std::array kActions{RebaseAction::Pick, RebaseAction::Reword, RebaseAction::Edit,
                              RebaseAction::Squash, RebaseAction::Fixup, RebaseAction::Drop};
// 按鍵和 git 待辦清單的縮寫相同 / The keys match the abbreviations of git's todo.
constexpr std::array<std::pair<RebaseAction, Qt::Key>, 6> kActionKeys{{{RebaseAction::Pick, Qt::Key_P},
                                                                        {RebaseAction::Reword, Qt::Key_R},
                                                                        {RebaseAction::Edit, Qt::Key_E},
                                                                        {RebaseAction::Squash, Qt::Key_S},
                                                                        {RebaseAction::Fixup, Qt::Key_F},
                                                                        {RebaseAction::Drop, Qt::Key_D}}};

bool joinsGroup(RebaseAction action) {
    return action == RebaseAction::Squash || action == RebaseAction::Fixup;
}

// 清單上的按鍵：Alt+↑／↓ 移動，字母（和 git 的縮寫相同）與 Delete 設定動作
// Keys on the list: Alt+Up/Down move, letters (git's abbreviations) and Delete set the action.
bool rebaseKey(const QKeyEvent* key, int* move, RebaseAction* action) {
    const Qt::KeyboardModifiers modifiers = key->modifiers() & ~Qt::KeypadModifier;
    if (modifiers == Qt::AltModifier && (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down)) {
        *move = key->key() == Qt::Key_Up ? -1 : 1;
        return true;
    }
    if (modifiers != Qt::NoModifier) {
        return false;
    }
    if (key->key() == Qt::Key_Delete) {
        *action = RebaseAction::Drop;
        return true;
    }
    for (const auto& [candidate, letter] : kActionKeys) {
        if (key->key() == letter) {
            *action = candidate;
            return true;
        }
    }
    return false;
}

/// 動作欄的下拉選單 / The drop-down of the action column.
class ActionDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex& index) const override {
        if (index.column() != kActionColumn) {
            return nullptr;
        }
        auto* combo = new QComboBox(parent);
        for (const RebaseAction action : kActions) {
            combo->addItem(InteractiveRebaseDialog::actionText(action), static_cast<int>(action));
        }
        // 選了就生效，不必再按 Enter / A choice applies at once, without another Enter.
        auto* self = const_cast<ActionDelegate*>(this);
        connect(combo, &QComboBox::activated, self, [self, combo] {
            emit self->commitData(combo);
            emit self->closeEditor(combo);
        });
        QTimer::singleShot(0, combo, &QComboBox::showPopup);
        return combo;
    }

    void setEditorData(QWidget* editor, const QModelIndex& index) const override {
        auto* combo = static_cast<QComboBox*>(editor);
        combo->setCurrentIndex(std::max(0, combo->findData(index.data(kActionRole))));
    }

    void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override {
        model->setData(index, static_cast<QComboBox*>(editor)->currentData(), kActionRole);
    }
};

}  // namespace

QString InteractiveRebaseDialog::actionText(RebaseAction action) {
    switch (action) {
    case RebaseAction::Pick:
        return tr("Pick");
    case RebaseAction::Reword:
        return tr("Reword");
    case RebaseAction::Edit:
        return tr("Edit");
    case RebaseAction::Squash:
        return tr("Squash");
    case RebaseAction::Fixup:
        return tr("Fixup");
    case RebaseAction::Drop:
        break;
    }
    return tr("Drop");
}

InteractiveRebaseDialog::InteractiveRebaseDialog(QWidget* parent, const QList<RebaseEntry>& original,
                                                 const QList<RebaseEntry>& arranged)
    : QDialog(parent),
      list_(new QTreeWidget(this)),
      messageLabel_(new QLabel(this)),
      message_(new QPlainTextEdit(this)),
      refreshTimer_(new QTimer(this)),
      original_(original) {
    setObjectName("interactiveRebaseDialog");
    setWindowTitle(tr("Interactive Rebase"));
    resize(scaled(kWindowWidth), scaled(kWindowHeight));
    refreshTimer_->setSingleShot(true);
    refreshTimer_->setInterval(0);
    connect(refreshTimer_, &QTimer::timeout, this, &InteractiveRebaseDialog::refreshRows);

    setupList(arranged);
    message_->setObjectName("rebaseMessage");
    const bool pushed = std::any_of(arranged.cbegin(), arranged.cend(), [](const RebaseEntry& entry) { return entry.pushed; });
    auto* note = new QLabel(tr("Commits are applied from top to bottom (oldest first); squash and fixup join the commit "
                               "above. Alt+Up/Down or drag to reorder."), this);
    note->setWordWrap(true);
    auto* warning = new QLabel(tr("Some of these commits were already pushed: rewriting them changes history that "
                                  "others may have."), this);
    warning->setWordWrap(true);
    warning->setVisible(pushed);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton* startButton = buttons->addButton(tr("Start Rebasing"), QDialogButtonBox::AcceptRole);
    startButton->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, &InteractiveRebaseDialog::start);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(note);
    layout->addWidget(warning);
    layout->addWidget(buildToolbar());
    layout->addWidget(buildSplitter(), 1);
    layout->addWidget(buttons);

    QAbstractItemModel* model = list_->model();
    const auto schedule = [this] {
        if (!updating_) {
            refreshTimer_->start();
        }
    };
    connect(model, &QAbstractItemModel::dataChanged, this, schedule);
    connect(model, &QAbstractItemModel::rowsInserted, this, schedule);
    connect(model, &QAbstractItemModel::rowsRemoved, this, schedule);
    connect(list_, &QTreeWidget::currentItemChanged, this, &InteractiveRebaseDialog::showMessage);
    connect(message_, &QPlainTextEdit::textChanged, this, &InteractiveRebaseDialog::storeMessage);
    if (list_->topLevelItemCount() > 0) {
        list_->setCurrentItem(list_->topLevelItem(0));
    }
    refreshRows();
}

void InteractiveRebaseDialog::setupList(const QList<RebaseEntry>& arranged) {
    list_->setObjectName("rebaseCommits");
    list_->setColumnCount(kColumnCount);
    list_->setHeaderLabels({tr("Action"), tr("Subject"), tr("Author"), tr("Hash")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::SelectedClicked |
                           QAbstractItemView::EditKeyPressed);
    list_->setItemDelegate(new ActionDelegate(list_));
    // 只能拖到列與列之間，提交不會變成別列的子項 / Drops land between rows only, never inside another commit.
    list_->setDragDropMode(QAbstractItemView::InternalMove);
    list_->setDefaultDropAction(Qt::MoveAction);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(kSubjectColumn, QHeaderView::Stretch);
    for (const int column : {kActionColumn, kAuthorColumn, kHashColumn}) {
        list_->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    list_->installEventFilter(this);
    for (const RebaseEntry& entry : arranged) {
        entries_.insert(entry.hash, entry);
        addRow(entry);
    }
}

QWidget* InteractiveRebaseDialog::buildSplitter() {
    auto* bottom = new QWidget(this);
    auto* bottomLayout = new QVBoxLayout(bottom);
    bottomLayout->setContentsMargins(0, 0, 0, 0);
    bottomLayout->addWidget(messageLabel_);
    bottomLayout->addWidget(message_, 1);
    auto* splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(list_);
    splitter->addWidget(bottom);
    splitter->setStretchFactor(0, kListStretch);
    splitter->setStretchFactor(1, kMessageStretch);
    return splitter;
}

QWidget* InteractiveRebaseDialog::buildToolbar() {
    auto* bar = new QWidget(this);
    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(toolBarMargins());
    layout->setSpacing(toolBarSpacing());
    for (const auto& binding : kActionKeys) {
        const RebaseAction action = binding.first;
        auto* button = new QToolButton(bar);
        button->setText(actionText(action));
        const QString keyText = QKeySequence(QKeyCombination(binding.second)).toString(QKeySequence::NativeText);
        button->setToolTip(QStringLiteral("%1 (%2)").arg(actionText(action), keyText));
        button->setAutoRaise(true);
        connect(button, &QToolButton::clicked, this, [this, action] { setSelectedAction(action); });
        layout->addWidget(button);
    }
    layout->addSpacing(uiUnit());
    const std::array moves{std::pair{-1, IconId::ArrowUp}, std::pair{1, IconId::ArrowDown}};
    for (const auto& move : moves) {
        const int direction = move.first;
        auto* button = new QToolButton(bar);
        button->setIcon(icon(move.second));
        const QString text = direction < 0 ? tr("Move Up (Alt+Up)") : tr("Move Down (Alt+Down)");
        button->setToolTip(text);
        button->setAccessibleName(text);
        button->setAutoRaise(true);
        connect(button, &QToolButton::clicked, this, [this, direction] { moveSelection(direction); });
        layout->addWidget(button);
    }
    layout->addStretch(1);
    return bar;
}

void InteractiveRebaseDialog::addRow(const RebaseEntry& entry) {
    auto* item = new QTreeWidgetItem(list_);
    item->setData(kActionColumn, kHashRole, entry.hash);
    item->setData(kActionColumn, kActionRole, static_cast<int>(entry.action));
    item->setText(kSubjectColumn, entry.subject);
    item->setText(kAuthorColumn, entry.author);
    item->setText(kHashColumn, entry.shortHash);
    if (entry.pushed) {
        item->setToolTip(kHashColumn, tr("Already pushed"));
    }
    item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsDragEnabled | Qt::ItemIsEditable);
}

RebaseAction InteractiveRebaseDialog::actionOf(const QTreeWidgetItem* item) const {
    return static_cast<RebaseAction>(item->data(kActionColumn, kActionRole).toInt());
}

QList<RebaseEntry> InteractiveRebaseDialog::plan() const {
    QList<RebaseEntry> result;
    for (int row = 0; row < list_->topLevelItemCount(); ++row) {
        const QTreeWidgetItem* item = list_->topLevelItem(row);
        RebaseEntry entry = entries_.value(item->data(kActionColumn, kHashRole).toString());
        entry.action = actionOf(item);
        result.append(entry);
    }
    return result;
}

void InteractiveRebaseDialog::refreshRows() {
    updating_ = true;
    for (int row = 0; row < list_->topLevelItemCount(); ++row) {
        QTreeWidgetItem* item = list_->topLevelItem(row);
        const RebaseAction action = actionOf(item);
        RebaseEntry& entry = entries_[item->data(kActionColumn, kHashRole).toString()];
        // 改成 reword 時先填入原訊息，使用者從原文改起 / A new reword starts from the original message.
        if (action == RebaseAction::Reword && entry.newMessage.isNull()) {
            entry.newMessage = entry.message;
        }
        const QString subject = action == RebaseAction::Reword ? entry.newMessage.section(u'\n', 0, 0) : entry.subject;
        item->setText(kActionColumn, actionText(action));
        item->setText(kSubjectColumn, joinsGroup(action) ? QStringLiteral("↳ ") + subject : subject);
        QFont font = list_->font();
        font.setStrikeOut(action == RebaseAction::Drop);
        for (int column = 0; column < kColumnCount; ++column) {
            item->setFont(column, font);
        }
    }
    updating_ = false;
    showMessage();
}

void InteractiveRebaseDialog::showMessage() {
    if (updating_) {
        return;
    }
    updating_ = true;
    messageTarget_.clear();
    QString text;
    QString label = tr("Message");
    QTreeWidgetItem* item = list_->currentItem();
    const QList<RebaseEntry> current = plan();
    const int row = item != nullptr ? list_->indexOfTopLevelItem(item) : -1;
    if (row >= 0 && row < current.size()) {
        const RebaseEntry& entry = current[row];
        const int head = entry.action == RebaseAction::Drop ? -1 : rebaseGroupHead(current, row);
        text = entry.message;
        if (head >= 0 && rebaseGroupHasSquash(current, head)) {
            messageTarget_ = current[head].hash;
            const QString edited = current[head].newMessage.trimmed();
            text = edited.isEmpty() || edited == current[head].message.trimmed() ? defaultSquashMessage(current, head)
                                                                                 : current[head].newMessage;
            label = tr("Message of the combined commit");
        } else if (head == row && entry.action == RebaseAction::Reword) {
            messageTarget_ = entry.hash;
            text = entry.newMessage;
            label = tr("New message");
        } else if (head >= 0 && head != row) {
            const RebaseEntry& kept = current[head];
            text = kept.action == RebaseAction::Reword ? kept.newMessage : kept.message;
            label = tr("Fixup keeps the message of %1").arg(kept.shortHash);
        }
    }
    message_->setPlainText(text);
    message_->setReadOnly(messageTarget_.isEmpty());
    messageLabel_->setText(label);
    updating_ = false;
}

void InteractiveRebaseDialog::storeMessage() {
    if (updating_ || messageTarget_.isEmpty() || !entries_.contains(messageTarget_)) {
        return;
    }
    RebaseEntry& entry = entries_[messageTarget_];
    entry.newMessage = message_->toPlainText();
    // 只更新那一列的標題，不重畫訊息框，游標才不會跳走 / Update only that row's subject so the caret stays put.
    updating_ = true;
    for (int row = 0; row < list_->topLevelItemCount(); ++row) {
        QTreeWidgetItem* item = list_->topLevelItem(row);
        if (item->data(kActionColumn, kHashRole).toString() == messageTarget_ && actionOf(item) == RebaseAction::Reword) {
            item->setText(kSubjectColumn, entry.newMessage.section(u'\n', 0, 0));
        }
    }
    updating_ = false;
}

void InteractiveRebaseDialog::setSelectedAction(RebaseAction action) {
    const QList<QTreeWidgetItem*> selected = list_->selectedItems();
    updating_ = true;
    for (QTreeWidgetItem* item : selected) {
        item->setData(kActionColumn, kActionRole, static_cast<int>(action));
    }
    updating_ = false;
    refreshRows();
    if (action == RebaseAction::Reword || action == RebaseAction::Squash) {
        message_->setFocus();
    }
}

void InteractiveRebaseDialog::moveSelection(int direction) {
    QList<int> rows;
    for (QTreeWidgetItem* item : list_->selectedItems()) {
        rows.append(list_->indexOfTopLevelItem(item));
    }
    std::sort(rows.begin(), rows.end());
    if (rows.isEmpty() || (direction < 0 && rows.first() == 0) ||
        (direction > 0 && rows.last() == list_->topLevelItemCount() - 1)) {
        return;
    }
    QTreeWidgetItem* current = list_->currentItem();
    if (direction > 0) {
        std::reverse(rows.begin(), rows.end());
    }
    updating_ = true;
    QList<QTreeWidgetItem*> moved;
    for (const int row : rows) {
        QTreeWidgetItem* item = list_->takeTopLevelItem(row);
        list_->insertTopLevelItem(row + direction, item);
        moved.append(item);
    }
    list_->setCurrentItem(current, kActionColumn, QItemSelectionModel::NoUpdate);
    for (QTreeWidgetItem* item : moved) {
        item->setSelected(true);
    }
    updating_ = false;
    refreshRows();
}

void InteractiveRebaseDialog::selectCommit(const QString& hash) {
    for (int row = 0; row < list_->topLevelItemCount(); ++row) {
        QTreeWidgetItem* item = list_->topLevelItem(row);
        if (item->data(kActionColumn, kHashRole).toString() == hash) {
            list_->setCurrentItem(item);
            list_->scrollToItem(item);
            return;
        }
    }
}

bool InteractiveRebaseDialog::eventFilter(QObject* watched, QEvent* event) {
    const bool press = event->type() == QEvent::KeyPress;
    if (watched != list_ || (!press && event->type() != QEvent::ShortcutOverride)) {
        return QDialog::eventFilter(watched, event);
    }
    int move = 0;
    RebaseAction action = RebaseAction::Pick;
    if (!rebaseKey(static_cast<QKeyEvent*>(event), &move, &action)) {
        return QDialog::eventFilter(watched, event);
    }
    // 先接下 ShortcutOverride，應用程式層級的快捷鍵才不會搶走這些按鍵
    // Accept the ShortcutOverride first so application-wide shortcuts cannot take these keys.
    event->accept();
    if (press) {
        if (move != 0) {
            moveSelection(move);
        } else {
            setSelectedAction(action);
        }
    }
    return true;
}

void InteractiveRebaseDialog::start() {
    const QList<RebaseEntry> current = plan();
    const QString error = validateRebasePlan(current);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, windowTitle(), error);
        return;
    }
    if (isUnchangedRebasePlan(current, original_)) {
        // 什麼都沒改就不必動到倉庫 / Nothing changed, so the repository is left alone.
        reject();
        return;
    }
    emit startRequested(current);
    accept();
}

}  // namespace je
