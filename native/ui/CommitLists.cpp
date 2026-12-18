#include "ui/CommitPanel.h"

#include "core/GitRepository.h"
#include "core/Settings.h"
#include "ui/ChangeTreeModel.h"
#include "ui/UiMetrics.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QApplicationStatic>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <utility>

namespace je {

namespace {

// 變更清單名稱上限，與 ChangeLists 的規則一致 / The changelist name limit, matching ChangeLists' rule.
constexpr int kMaxListName = 120;
// 篩選欄停止輸入後多久重建樹 / How long after typing stops the filter rebuilds the tree.
constexpr int kFilterDelayMs = 100;
// 預覽只顯示區塊開頭，超長區塊不拖慢對話框 / The preview shows only a hunk's start, so huge hunks never slow the dialog.
constexpr qsizetype kPreviewBytes = 32768;
// 「移動行」對話框以 16 像素行高設計的大小 / The Move Lines dialog's size, designed for a 16-pixel line height.
constexpr int kHunkDialogWidth = 620;
constexpr int kHunkDialogHeight = 480;

// 關閉專案後仍要寫完已接受的分類。序列化讀寫也避免快速切回專案時載入舊版本。
// 隨 QApplication 一起銷毀，不是在行程結束時：那時工作執行緒已被系統終止，QThreadPool 的解構會永遠等下去。
// Finish accepted edits after closing a project. Serial reads and writes avoid loading an older version on reopen.
// It is destroyed with QApplication, not at process exit: by then Windows has ended the worker threads and the
// QThreadPool destructor would wait for them forever.
struct ListPool final : QThreadPool {
    ListPool() { setMaxThreadCount(1); }
};

Q_APPLICATION_STATIC(ListPool, listPoolInstance)

QThreadPool* listPool() {
    return listPoolInstance();
}

QString draftKey(const QString& root, const QString& list) {
    return root + QChar::Null + list;
}

QString storageKey(const QString& root) {
    return projectKey(root, QStringLiteral("git/changelists"));
}

QAction* option(QMenu* menu, const QString& name, const QString& id) {
    auto* action = menu->addAction(name);
    action->setObjectName(id);
    action->setCheckable(true);
    return action;
}

QString destination(QWidget* parent, const QString& title, const QStringList& names, bool editable) {
    bool ok = false;
    const auto name = QInputDialog::getItem(parent, title, QCoreApplication::translate("CommitPanel", "Destination changelist"),
                                            names, 0, editable, &ok);
    return ok ? name.trimmed() : QString();
}

void populateHunks(QListWidget* rows, const GitPatch& patch, const FileAssignment& before, int firstLine, int lastLine) {
    const bool stale = patch.fingerprint != before.fingerprint;
    for (int i = 0; i < patch.hunks.size(); ++i) {
        const auto& hunk = patch.hunks.at(i);
        const int start = hunk.count == 0 ? hunk.start + 1 : hunk.start;
        const int end = qMax(hunk.start + hunk.count - 1, start);
        const bool selected = firstLine >= 0 && end >= firstLine && start <= lastLine;
        const auto label = hunk.count == 0 ? QCoreApplication::translate("CommitPanel", "Deletion after line %1").arg(hunk.start)
                                            : QCoreApplication::translate("CommitPanel", "Lines %1–%2").arg(start).arg(end);
        const auto owner = !stale && i < before.hunks.size() ? before.hunks.at(i).list : before.list;
        auto* item = new QListWidgetItem(label + QStringLiteral("   ") + owner, rows);
        item->setCheckState(selected ? Qt::Checked : Qt::Unchecked);
        if (selected && rows->currentRow() < 0) {
            rows->setCurrentRow(i);
        }
    }
    if (rows->currentRow() < 0) {
        rows->setCurrentRow(0);
    }
}

QComboBox* addDestination(QDialog& dialog, QVBoxLayout* layout, QListWidget* rows, const QStringList& names) {
    auto* target = new QComboBox(&dialog);
    target->setEditable(true);
    target->setInsertPolicy(QComboBox::NoInsert);
    target->addItems(names);
    target->setCurrentIndex(-1);
    target->lineEdit()->setPlaceholderText(QCoreApplication::translate("CommitPanel", "Choose or type a changelist name"));
    layout->addWidget(target);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    auto* ok = buttons->button(QDialogButtonBox::Ok);
    const auto validate = [rows, target, ok] {
        const auto name = target->currentText().trimmed();
        bool checked = false;
        for (int row = 0; !checked && row < rows->count(); ++row) {
            checked = rows->item(row)->checkState() == Qt::Checked;
        }
        ok->setEnabled(checked && !name.isEmpty() && name.size() <= kMaxListName);
    };
    QObject::connect(target, &QComboBox::currentTextChanged, &dialog, validate);
    QObject::connect(rows, &QListWidget::itemChanged, &dialog, validate);
    validate();
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    return target;
}

}  // namespace

QWidget* CommitPanel::buildListBar() {
    auto* bar = new QWidget(this);
    list_ = new QComboBox(bar);
    list_->setObjectName("commitChangelist");
    list_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    list_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    list_->setToolTip(tr("New changes go to the active changelist (★)."));
    connect(list_, &QComboBox::currentIndexChanged, this, &CommitPanel::rebuild);

    listActions_ = new QToolButton(bar);
    listActions_->setText(tr("Lists"));
    listActions_->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(listActions_);
    listActions_->setMenu(menu);
    menu->addAction(tr("New Changelist…"), this, [this] { editList(true); })->setObjectName("newChangelist");
    menu->addAction(tr("Edit Changelist…") + QStringLiteral("\tF2"), this, [this] { editList(false); });
    auto* remove = menu->addAction(tr("Delete Changelist…"), this, &CommitPanel::deleteList);
    remove->setObjectName("deleteChangelist");
    auto* activate = menu->addAction(tr("Set Active Changelist") + QStringLiteral("\tCtrl+Space"), this, &CommitPanel::activateList);
    menu->addSeparator();
    auto* move = menu->addAction(tr("Move to Another Changelist…") + QStringLiteral("\tAlt+Shift+M"), this, [this] { moveSelection(); });
    connect(menu, &QMenu::aboutToShow, this, [this, remove, activate, move] {
        remove->setEnabled(lists_.names().size() > 1);
        activate->setEnabled(visibleList() != lists_.active());
        move->setEnabled(tree_->selectionModel()->hasSelection());
    });
    options_ = new QToolButton(bar);
    buildOptions();

    filter_ = new QLineEdit(bar);
    filter_->setObjectName("commitPathFilter");
    filter_->setPlaceholderText(tr("Filter changed files"));
    filter_->setClearButtonEnabled(true);
    auto* timer = new QTimer(bar);
    timer->setSingleShot(true);
    connect(filter_, &QLineEdit::textChanged, timer, [this, timer] {
        ++revision_;
        rebuilding_ = true;
        updateControls();
        timer->start(kFilterDelayMs);
    });
    connect(timer, &QTimer::timeout, this, &CommitPanel::rebuild);

    auto* layout = new QVBoxLayout(bar);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    row->addWidget(list_, 1);
    row->addWidget(listActions_);
    row->addWidget(options_);
    layout->addLayout(row);
    layout->addWidget(filter_);
    return bar;
}

void CommitPanel::buildOptions() {
    options_->setText(tr("Options"));
    options_->setToolTip(tr("Show Commit Options (Ctrl+O)"));
    options_->setObjectName("commitOptions");
    options_->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(options_);
    options_->setMenu(menu);
    directories_ = option(menu, tr("Group by Directory") + QStringLiteral("\tCtrl+Alt+P"), "groupDirectory");
    modules_ = option(menu, tr("Group by Module") + QStringLiteral("\tCtrl+Alt+M"), "groupModule");
    unversioned_ = option(menu, tr("Show Unversioned Files"), "showUnversioned");
    unversioned_->setChecked(true);
    for (auto* action : {directories_, modules_, unversioned_}) {
        connect(action, &QAction::toggled, this, &CommitPanel::rebuild);
    }
    menu->addSeparator();
    signOff_ = option(menu, tr("Add Signed-off-by Trailer"), "signOff");
    menu->addAction(tr("Toggle Amend") + QStringLiteral("\tAlt+M"), this, &CommitPanel::toggleAmend);
    menu->addAction(tr("Commit Message History") + QStringLiteral("\tCtrl+M"), this, &CommitPanel::showMessageHistory);
}

void CommitPanel::showOptions() {
    options_->menu()->popup(options_->mapToGlobal(options_->rect().bottomLeft()));
}

bool CommitPanel::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) {
        return QWidget::eventFilter(watched, event);
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    const auto chord = key->keyCombination().toCombined();
    std::function<void()> action;
    if (chord == (Qt::CTRL | Qt::Key_O).toCombined()) {
        action = [this] { showOptions(); };
    } else if (watched == tree_ || watched == list_ || watched == filter_) {
        if (chord == (Qt::CTRL | Qt::Key_Space).toCombined()) {
            action = [this] { activateList(); };
        } else if (chord == (Qt::ALT | Qt::SHIFT | Qt::Key_M).toCombined()) {
            action = [this] { moveSelection(); };
        } else if (chord == Qt::Key_F2 || chord == (Qt::SHIFT | Qt::Key_F6).toCombined()) {
            action = [this] { editList(false); };
        } else if (chord == (Qt::CTRL | Qt::ALT | Qt::Key_P).toCombined()) {
            action = [this] { directories_->toggle(); };
        } else if (chord == (Qt::CTRL | Qt::ALT | Qt::Key_M).toCombined()) {
            action = [this] { modules_->toggle(); };
        } else if (chord == (Qt::CTRL | Qt::ALT | Qt::Key_Z).toCombined()) {
            action = [this] { rollback(selectedEntries()); };
        } else if (chord == (Qt::CTRL | Qt::ALT | Qt::Key_A).toCombined()) {
            action = [this] { addToVcs(selectedEntries()); };
        }
    }
    if (!action) {
        return QWidget::eventFilter(watched, event);
    }
    event->accept();
    if (event->type() == QEvent::KeyPress && !key->isAutoRepeat() && canOperate()) {
        action();
    }
    return true;
}

QString CommitPanel::visibleList() const {
    return list_->currentData().toString();
}

void CommitPanel::switchDraft(const QString& key) {
    if (draftKey_ == key) {
        return;
    }
    if (!draftKey_.isEmpty() && !message_->document()->isEmpty()) {
        drafts_.insert(draftKey_, message_->toPlainText());
    }
    draftKey_ = key;
    message_->setPlainText(drafts_.take(key));
}

void CommitPanel::resetProject() {
    ++revision_;
    afterRebuild_ = {};
    switchDraft({});
    loaded_ = false;
    running_ = false;
    rebuilding_ = false;
    lists_ = ChangeLists{};
    model_->reset({});
    const QSignalBlocker block(list_);
    list_->clear();
    filter_->clear();
    amend_->setChecked(false);
    signOff_->setChecked(false);
    updateControls();
}

void CommitPanel::saveLists() {
    const auto root = repository_->root();
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher] {
        if (!watcher->result()) {
            emit message(tr("Could not save changelists."));
        }
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run(listPool(), [snapshot = lists_, root] {
        auto settings = openSettings();
        settings->setValue(storageKey(root), snapshot.serialize());
        settings->sync();
        return settings->status() == QSettings::NoError;
    }));
}

void CommitPanel::refreshNames(const QString& selected) {
    switchDraft(draftKey(repository_->root(), selected));
    const QSignalBlocker block(list_);
    list_->clear();
    for (const auto& name : lists_.names()) {
        list_->addItem(name == lists_.active() ? QStringLiteral("★ ") + name : name, name);
    }
    list_->setCurrentIndex(list_->findData(selected));
}

void CommitPanel::rebuild() {
    if (!repository_->hasStatus() || running_) {
        updateControls();
        return;
    }
    const ChangeFilter filter{repository_->root(), visibleList(), filter_->text().trimmed(),
                              directories_->isChecked(), modules_->isChecked(), unversioned_->isChecked()};
    auto next = std::make_shared<ChangeTree>();
    next->files = repository_->status().files;
    next->checks = model_->checks();
    checksChanged_ = false;
    next->lists = lists_;
    rebuilding_ = true;
    updateControls();
    auto* watcher = new QFutureWatcher<void>(this);
    connect(watcher, &QFutureWatcher<void>::finished, this, [this, watcher, next, revision = ++revision_] {
        watcher->deleteLater();
        if (revision != revision_) {
            return;
        }
        if (checksChanged_) {
            rebuild();
            return;
        }
        loaded_ = true;
        lists_ = next->lists;
        refreshNames(next->visibleList);
        // 只有一份清單時，每個路徑的歸屬已確定，首次載入大型倉庫不必寫出整份狀態。
        // A sole list implies every assignment. Avoid writing the full status on first opening a large project.
        if (next->reconciled && lists_.names().size() > 1) {
            saveLists();
        }
        model_->reset(std::move(*next));
        tree_->expandToDepth(0);
        rebuilding_ = false;
        updateControls();
        if (afterRebuild_) {
            std::exchange(afterRebuild_, {})();
        }
    });
    watcher->setFuture(QtConcurrent::run(listPool(), [next, filter, load = !loaded_] {
        if (load) {
            const auto bytes = openSettings()->value(storageKey(filter.root)).toByteArray();
            next->lists = ChangeLists::deserialize(bytes);
        }
        next->build(filter);
    }));
}

bool CommitPanel::canOperate() const {
    return repository_->hasStatus() && loaded_ && !rebuilding_ && !running_;
}

void CommitPanel::updateControls() {
    updateOperationBar();
    const bool available = canOperate();
    list_->setEnabled(loaded_ && !running_);
    listActions_->setEnabled(available);
    options_->setEnabled(loaded_ && !running_);
    tree_->setEnabled(loaded_ && !running_);
    amend_->setEnabled(!running_);
    commitButton_->setEnabled(available && repository_->operation() == GitOperation::None);
    commitOptions_->setEnabled(commitButton_->isEnabled());
}

void CommitPanel::activateList() {
    if (canOperate() && lists_.activate(visibleList())) {
        saveLists();
        refreshNames(lists_.active());
    }
}

void CommitPanel::editList(bool create) {
    const auto revision = revision_;
    const auto initial = create ? QString() : visibleList();
    bool ok = false;
    const auto title = create ? tr("New Changelist…") : tr("Edit Changelist…");
    const auto name = QInputDialog::getText(this, title, tr("Changelist name"), QLineEdit::Normal, initial, &ok).trimmed();
    if (!ok || !canOperate() || revision_ != revision) {
        return;
    }
    if (!(create ? lists_.create(name) : lists_.rename(initial, name))) {
        emit message(tr("Use a unique changelist name of 1–120 characters."));
        return;
    }
    if (!create) {
        draftKey_ = draftKey(repository_->root(), name);
    }
    saveLists();
    refreshNames(name);
    rebuild();
}

void CommitPanel::deleteList() {
    const auto revision = revision_;
    auto names = lists_.names();
    const auto previous = visibleList();
    names.removeOne(previous);
    if (names.isEmpty()) {
        return;
    }
    const auto target = destination(this, tr("Delete %1 and move its changes").arg(previous), names, false);
    if (canOperate() && revision == revision_ && lists_.remove(previous, target)) {
        const auto key = draftKey(repository_->root(), target);
        if (!message_->document()->isEmpty()) {
            auto& destinationDraft = drafts_[key];
            if (!destinationDraft.isEmpty()) {
                destinationDraft.append(QStringLiteral("\n\n"));
            }
            destinationDraft.append(message_->toPlainText());
            message_->clear();
        }
        saveLists();
        refreshNames(target);
        rebuild();
    }
}

void CommitPanel::moveSelection(bool wholeFile) {
    const auto selection = selections(false);
    if (selection.isEmpty()) {
        emit message(tr("Select files or changes to move."));
        return;
    }
    const auto revision = revision_;
    auto names = lists_.names();
    if (!wholeFile) {
        names.removeOne(visibleList());
    }
    const auto target = destination(this, tr("Move to Another Changelist…"), names, true);
    if (!canOperate() || target.isEmpty() || revision != revision_) {
        return;
    }
    auto next = lists_;
    if (!names.contains(target) && !next.create(target)) {
        emit message(tr("Use a unique changelist name of 1–120 characters."));
        return;
    }
    for (const auto& item : selection) {
        const bool moved = wholeFile || item.hunks.isEmpty() ? next.moveFiles({item.path}, target)
                                                             : next.moveAssigned(item.path, item.hunks, target);
        if (!moved) {
            return;
        }
    }
    lists_ = std::move(next);
    saveLists();
    rebuild();
}

void CommitPanel::moveChangedLines(const QString& path, int firstLine, int lastLine) {
    if (!loaded_ || !repository_->hasStatus() || running_ || path.isEmpty()) {
        return;
    }
    auto patch = std::make_shared<GitPatch>();
    auto error = std::make_shared<QString>();
    repository_->runTask(GitRepository::Lane::Read, this, [patch, path, error](const GitContext& ctx) {
        *patch = readGitPatch(ctx, path, error.get());
    }, [this, firstLine, lastLine, patch, error, expected = repository_->checkpoint()] {
        if (!error->isEmpty()) {
            emit message(*error);
        } else if (repository_->checkpoint() == expected && !running_) {
            showHunks(*patch, firstLine, lastLine);
        }
    });
}

void CommitPanel::showHunks(const GitPatch& patch, int firstLine, int lastLine) {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Move Lines to Another Changelist…"));
    dialog.setObjectName("moveChangedLines");
    dialog.resize(scaled(kHunkDialogWidth), scaled(kHunkDialogHeight));
    auto* layout = new QVBoxLayout(&dialog);
    auto* path = new QLabel(patch.path, &dialog);
    path->setTextFormat(Qt::PlainText);
    layout->addWidget(path);
    lists_.ensureFile(patch.path);
    const auto before = lists_.file(patch.path);
    const bool stale = !before.hunks.isEmpty() && patch.fingerprint != before.fingerprint;
    if (stale) {
        auto* warning = new QLabel(tr("This file changed. Unselected hunks will return to %1.").arg(before.list), &dialog);
        warning->setTextFormat(Qt::PlainText);
        warning->setWordWrap(true);
        layout->addWidget(warning);
    }
    auto* rows = new QListWidget(&dialog);
    rows->setObjectName("hunkRows");
    auto* preview = new QPlainTextEdit(&dialog);
    preview->setReadOnly(true);
    preview->setLineWrapMode(QPlainTextEdit::NoWrap);
    connect(rows, &QListWidget::currentRowChanged, preview, [preview, &patch](int row) {
        if (row >= 0) {
            preview->setPlainText(QString::fromUtf8(patch.hunks.at(row).body.left(kPreviewBytes)));
        }
    });
    populateHunks(rows, patch, before, firstLine, lastLine);
    layout->addWidget(rows, 1);
    layout->addWidget(preview, 1);
    auto* target = addDestination(dialog, layout, rows, lists_.names());
    connect(repository_, &GitRepository::rootChanged, &dialog, &QDialog::reject);
    const auto checkpoint = repository_->checkpoint();
    if (dialog.exec() != QDialog::Accepted || checkpoint != repository_->checkpoint() || running_ ||
        before != lists_.file(patch.path)) {
        return;
    }
    QSet<int> selected;
    for (int i = 0; i < rows->count(); ++i) {
        if (rows->item(i)->checkState() == Qt::Checked) {
            selected.insert(i);
        }
    }
    const auto name = target->currentText().trimmed();
    auto next = lists_;
    if ((!next.names().contains(name) && !next.create(name)) || !next.moveHunks(patch, selected, name)) {
        emit message(tr("Select changes and choose a destination changelist."));
        return;
    }
    ++revision_;
    lists_ = std::move(next);
    saveLists();
    rebuilding_ = true;
    updateControls();
    repository_->scheduleRefresh();
}

}  // namespace je
