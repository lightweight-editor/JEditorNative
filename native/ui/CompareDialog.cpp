#include "ui/CompareDialog.h"

#include "core/Comparison.h"
#include "core/LspTypes.h"
#include "core/TextEncodings.h"
#include "ui/CodeEditor.h"
#include "ui/DiffView.h"
#include "ui/UiMetrics.h"

#include <QAbstractTableModel>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QPushButton>
#include <QKeyEvent>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <memory>

namespace je {
namespace {

constexpr int kWidth = 940;
constexpr int kHeight = 590;
constexpr int kPickerWidth = 640;

QLabel* label(QWidget* parent, const QString& text) {
    auto* view = new QLabel(parent);
    view->setTextFormat(Qt::PlainText);
    view->setText(text);
    view->setWordWrap(true);
    view->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return view;
}

template<typename Work, typename Done>
void background(QObject* context, Work work, Done done) {
    using Result = std::invoke_result_t<Work>;
    auto* watcher = new QFutureWatcher<Result>(context);
    QObject::connect(watcher, &QFutureWatcher<Result>::finished, context, [watcher, done] {
        watcher->deleteLater();
        done(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
}

QStringList dirtyPaths(const ComparisonHooks& hooks) {
    QStringList dirty;
    if (hooks.editors) {
        for (auto* editor : hooks.editors()) {
            if (editor->document()->isModified() && !editor->filePath().isEmpty()) {
                dirty.append(editor->filePath());
            }
        }
    }
    return dirty;
}

struct FilePair {
    TextSnapshot left;
    TextSnapshot right;

    QString error() const { return left.error.isEmpty() ? right.error : left.error; }
};

FilePair readFiles(const QString& left, const QString& right, const QStringList& dirty) {
    FilePair pair;
    if (QFileInfo(left) == QFileInfo(right)) {
        pair.left.error = QObject::tr("Choose two different files.");
        return pair;
    }
    for (const auto& path : dirty) {
        if (QFileInfo(path) == QFileInfo(left) || QFileInfo(path) == QFileInfo(right)) {
            pair.left.error = QObject::tr("Save or close the affected editors first. %1").arg(path);
            return pair;
        }
    }
    pair.left = readComparisonFile(left, false);
    pair.right = readComparisonFile(right, true);
    return pair;
}

// 將草稿套用成編輯器的一次修改，儲存時仍由原編輯器處理編碼與換行。
// The draft becomes one undoable editor change. The editor retains its encoding and line separator.
class FileComparisonDialog final : public QDialog {
public:
    FileComparisonDialog(QWidget* parent, const QString& left, const QString& right, const ComparisonHooks& hooks)
        : QDialog(parent), hooks_(hooks), status_(label(this, tr("Comparing…"))), apply_(new QPushButton(tr("Apply to Editor"), this)) {
        setObjectName("fileComparison");
        setWindowTitle(tr("Compare Files"));
        auto* layout = new QVBoxLayout(this);
        auto* actions = new QHBoxLayout;
        actions->addWidget(status_, 1);
        actions->addWidget(apply_);
        apply_->setObjectName("applyDraft");
        apply_->setEnabled(false);
        apply_->setAutoDefault(false);
        layout->addLayout(actions);
        connect(apply_, &QPushButton::clicked, this, [this] { apply(); });
        background(this, [left, right, dirty = dirtyPaths(hooks)] { return readFiles(left, right, dirty); },
                   [this, layout](const FilePair& pair) {
            if (!pair.error().isEmpty()) {
                status_->setText(pair.error());
                return;
            }
            pair_ = pair;
            view_ = new DiffView(this, pair.left.path, pair.left.text, pair.right.path, pair.right.text, DiffView::Mode::Draft);
            layout->insertWidget(0, view_, 1);
            status_->setText(tr("Edit the right pane, then apply it to the editor. %1 · %2")
                                 .arg(pair.right.encoding, lineSeparatorName(pair.right.separator)));
            connect(view_->rightEditor(), &QPlainTextEdit::modificationChanged, apply_, &QWidget::setEnabled);
            view_->rightEditor()->setFocus();
        });
    }

protected:
    void reject() override {
        if (view_ && view_->rightEditor()->document()->isModified()
            && QMessageBox::question(this, windowTitle(), tr("Discard the unapplied draft?"),
                                     QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
        QDialog::reject();
    }

private:
    void fail(const QString& error) {
        status_->setText(error);
        apply_->setEnabled(view_->rightEditor()->document()->isModified());
        view_->setEnabled(true);
    }

    void apply() {
        apply_->setEnabled(false);
        view_->setEnabled(false);
        status_->setText(tr("Checking for changes…"));
        const QString text = view_->draftText();
        background(this, [snapshot = pair_, text, dirty = dirtyPaths(hooks_)] {
            const auto files = readFiles(snapshot.left.path, snapshot.right.path, dirty);
            if (!files.error().isEmpty()) {
                return files.error();
            }
            if (files.left.digest != snapshot.left.digest || files.right.digest != snapshot.right.digest) {
                return tr("A file has changed. Compare it again before applying.");
            }
            if (!encodeText(text, snapshot.right.encoding)) {
                return tr("The current encoding cannot represent this draft.");
            }
            return QString();
        }, [this, text](const QString& error) {
            if (!error.isEmpty()) {
                fail(error);
                return;
            }
            const auto& right = pair_.right;
            if (!isVisible() || !hooks_.openEditor) {
                return;
            }
            const auto dirty = dirtyPaths(hooks_);
            if (std::any_of(dirty.cbegin(), dirty.cend(), [this](const QString& path) {
                    return pathKey(path) == pathKey(pair_.left.path) || pathKey(path) == pathKey(pair_.right.path);
                })) {
                fail(tr("A file has changed. Compare it again before applying."));
                return;
            }
            auto* editor = hooks_.openEditor(right.path);
            if (!editor || !isVisible() || editor->isReadOnly() || editor->document()->isModified() || editor->changedOnDisk()
                || pathKey(editor->filePath()) != pathKey(right.path) || editor->currentText() != right.text
                || editor->encodingName() != right.encoding || editor->lineSeparator() != right.separator) {
                fail(tr("A file has changed. Compare it again before applying."));
                return;
            }
            editor->replaceAllText(text);
            accept();
        });
    }

    ComparisonHooks hooks_;
    FilePair pair_;
    QLabel* status_;
    QPushButton* apply_;
    DiffView* view_ = nullptr;
};

// 目錄差異可能有數萬筆，僅在要求資料時建立畫面上的文字。
// A folder can contain thousands of changes. Format visible cells on demand.
class FolderModel final : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(folders.differences.size());
    }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 2; }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
            return section == 0 ? tr("File") : tr("Difference");
        }
        return {};
    }
    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::ToolTipRole)) {
            return {};
        }
        const auto& row = folders.differences.at(index.row());
        if (index.column() == 0) {
            return row.relative;
        }
        return row.left.isEmpty() ? tr("Right only") : row.right.isEmpty() ? tr("Left only") : tr("Changed");
    }

    void reset(const FolderComparison& result) {
        beginResetModel();
        folders = result;
        endResetModel();
    }

    FolderComparison folders;
};

struct TransferPreview {
    QList<FileTransfer> files;
    QSet<QString> paths;
    int replacements = 0;
};

class TransferModel final : public QAbstractListModel {
public:
    explicit TransferModel(const QList<FileTransfer>& plan, QObject* parent) : QAbstractListModel(parent), plan_(plan) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(plan_.size());
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::ToolTipRole)) {
            return {};
        }
        const auto& item = plan_.at(index.row());
        return (item.destinationHash.isEmpty() ? tr("Create %1") : tr("Replace %1")).arg(item.destination);
    }

private:
    QList<FileTransfer> plan_;
};

class FolderDialog final : public QDialog {
public:
    FolderDialog(QWidget* parent, const QString& left, const QString& right, const ComparisonHooks& hooks)
        : QDialog(parent), left_(left), right_(right), hooks_(hooks), model_(new FolderModel(this)), table_(new QTableView(this)),
          direction_(new QComboBox(this)), status_(label(this, {})), stop_(new QPushButton(tr("Stop"), this)) {
        setObjectName("folderComparison");
        setWindowTitle(tr("Compare Folders"));
        auto* layout = new QVBoxLayout(this);
        layout->addWidget(label(this, tr("Left  %1\nRight  %2").arg(left, right)));
        table_->setModel(model_);
        table_->setSelectionBehavior(QAbstractItemView::SelectRows);
        table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        table_->verticalHeader()->hide();
        table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        layout->addWidget(table_, 1);
        auto* bottom = new QHBoxLayout;
        bottom->addWidget(status_, 1);
        bottom->addWidget(stop_);
        layout->addLayout(bottom);
        makeActions(layout);
        connect(table_, &QTableView::doubleClicked, this, [this](const QModelIndex& index) { preview(index); });
        stop_->setAutoDefault(false);
        connect(stop_, &QPushButton::clicked, this, [this] { cancel_->store(true); });
        refresh();
    }

    ~FolderDialog() override { cancel_->store(true); }

private:
    void makeActions(QVBoxLayout* layout) {
        tools_ = new QWidget(this);
        auto* row = new QHBoxLayout(tools_);
        row->setContentsMargins(0, 0, 0, 0);
        auto* refreshButton = new QPushButton(tr("Refresh"), tools_);
        auto* selected = new QPushButton(tr("Synchronize Selected") + QStringLiteral("  ↵"), tools_);
        auto* all = new QPushButton(tr("Synchronize All") + QStringLiteral("  Ctrl+↵"), tools_);
        for (auto* button : {refreshButton, selected, all}) {
            button->setAutoDefault(false);
        }
        direction_->addItems({tr("Left → Right"), tr("Right → Left")});
        row->addWidget(refreshButton);
        row->addStretch();
        row->addWidget(direction_);
        row->addWidget(selected);
        row->addWidget(all);
        layout->addWidget(tools_);
        connect(refreshButton, &QPushButton::clicked, this, [this] { refresh(); });
        connect(selected, &QPushButton::clicked, this, [this] { prepare(false); });
        connect(all, &QPushButton::clicked, this, [this] { prepare(true); });
        table_->installEventFilter(this);
    }

    bool eventFilter(QObject* object, QEvent* event) override {
        // 表格本身會攔截 Enter，在送進儲存格編輯器之前處理。
        // Item views reserve Enter for their own editor. Handle it before the view consumes it.
        if (object == table_ && tools_->isEnabled()
            && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
            const auto* key = static_cast<QKeyEvent*>(event);
            const auto modifiers = key->modifiers() & ~Qt::KeypadModifier;
            if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
                && (modifiers == Qt::NoModifier || modifiers == Qt::ControlModifier)) {
                event->accept();
                if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) {
                    prepare(modifiers == Qt::ControlModifier);
                }
                return true;
            }
        }
        return QDialog::eventFilter(object, event);
    }

    void preview(const QModelIndex& index) {
        const auto& file = model_->folders.differences.at(index.row());
        if (file.left.isEmpty() || file.right.isEmpty()) {
            status_->setText(tr("This file exists on only one side. Choose a copy direction to synchronize it."));
            return;
        }
        showComparison(parentWidget(), ComparisonKind::Files, QDir(left_).filePath(file.relative),
                       QDir(right_).filePath(file.relative), hooks_);
    }

    void setBusy(bool busy, const QString& message) {
        tools_->setEnabled(!busy);
        table_->setEnabled(!busy);
        stop_->setVisible(busy);
        status_->setText(message);
        if (!busy) {
            table_->setFocus();
        }
    }

    void refresh(const QString& outcome = {}) {
        cancel_ = std::make_shared<std::atomic_bool>(false);
        model_->reset({});
        setBusy(true, tr("Comparing…"));
        background(this, [left = left_, right = right_, flag = cancel_] { return compareFolders(left, right, *flag); },
                   [this, outcome](const FolderComparison& result) {
            model_->reset(result);
            const auto summary = tr("%1 different · %2 identical · %3 skipped. Links, VCS metadata and path conflicts are skipped.")
                                     .arg(result.differences.size()).arg(result.identical).arg(result.skipped);
            setBusy(false, (outcome + u' ' + (result.error.isEmpty() ? summary : result.error)).trimmed());
            if (model_->rowCount()) {
                table_->selectionModel()->setCurrentIndex(model_->index(0, 0),
                                                           QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            }
        });
    }

    void prepare(bool all) {
        QList<int> indexes;
        if (all) {
            for (int i = 0; i < model_->rowCount(); ++i) {
                indexes.append(i);
            }
        } else {
            const auto rows = table_->selectionModel()->selectedRows();
            for (const auto& row : rows) {
                indexes.append(row.row());
            }
        }
        const auto direction = direction_->currentIndex() == 0 ? CopyDirection::ToRight : CopyDirection::ToLeft;
        setBusy(true, tr("Preparing preview…"));
        background(this, [folders = model_->folders, indexes, direction, flag = cancel_] {
            TransferPreview plan;
            plan.files = planTransfers(folders, indexes, direction);
            for (const auto& file : std::as_const(plan.files)) {
                if (flag->load()) {
                    break;
                }
                plan.paths.insert(pathKey(file.source));
                plan.paths.insert(pathKey(file.destination));
                if (!file.destinationHash.isEmpty()) {
                    ++plan.replacements;
                }
            }
            return plan;
        }, [this, direction](const TransferPreview& plan) {
            setBusy(false, {});
            if (plan.files.isEmpty() || cancel_->load()) {
                status_->setText(tr("No files to copy in this direction."));
                cancel_->store(false);
                return;
            }
            confirm(plan, direction);
        });
    }

    void confirm(const TransferPreview& plan, CopyDirection direction) {
        auto* dialog = new QDialog(this);
        dialog->setObjectName("confirmCopies");
        dialog->setWindowTitle(tr("Review Synchronization"));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        auto* layout = new QVBoxLayout(dialog);
        const QString summary = tr("Copy %1 files from %2 to %3. Replace %4 existing files. No files will be deleted.")
                                    .arg(QString::number(plan.files.size()), direction == CopyDirection::ToRight ? left_ : right_,
                                         direction == CopyDirection::ToRight ? right_ : left_, QString::number(plan.replacements));
        layout->addWidget(label(dialog, summary));
        auto* details = new QListView(dialog);
        details->setUniformItemSizes(true);
        details->setTextElideMode(Qt::ElideMiddle);
        details->setModel(new TransferModel(plan.files, details));
        layout->addWidget(details, 1);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
        buttons->button(QDialogButtonBox::Ok)->setText(tr("Copy Files"));
        buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
        connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
        connect(dialog, &QDialog::accepted, this, [this, plan] { copy(plan); });
        dialog->resize(scaled(kPickerWidth), scaled(kHeight / 2));
        dialog->open();
    }

    void copy(const TransferPreview& plan) {
        cancel_ = std::make_shared<std::atomic_bool>(false);
        setBusy(true, tr("Copying files…"));
        // 同步期間仍可繼續編輯，遇到新改動就停止，不把舊的比較結果寫回去。
        // Stop when an affected buffer is edited while copying, including tabs opened after confirmation.
        auto* monitor = new QTimer(this);
        constexpr int kEditCheckMs = 100;
        connect(monitor, &QTimer::timeout, this, [this, plan] {
            const auto paths = dirtyPaths(hooks_);
            for (const auto& path : paths) {
                if (plan.paths.contains(pathKey(path))) {
                    cancel_->store(true);
                    break;
                }
            }
        });
        monitor->start(kEditCheckMs);
        background(this, [plan, blocked = dirtyPaths(hooks_), flag = cancel_] {
            return copyComparedFiles(plan.files, blocked, *flag);
        }, [this, monitor](const TransferResult& result) {
            monitor->stop();
            monitor->deleteLater();
            const QString message = tr("Copied %1 files.").arg(result.copied) + u' ' + result.error;
            if (cancel_->load()) {
                model_->reset({});
                setBusy(false, message);
            } else {
                refresh(message);
            }
        });
    }

    QString left_;
    QString right_;
    ComparisonHooks hooks_;
    FolderModel* model_;
    QTableView* table_;
    QComboBox* direction_;
    QLabel* status_;
    QPushButton* stop_;
    QWidget* tools_ = nullptr;
    std::shared_ptr<std::atomic_bool> cancel_;
};

QLineEdit* pathRow(QFormLayout* form, const QString& caption, const QString& value, bool folders) {
    auto* row = new QHBoxLayout;
    auto* path = new QLineEdit(value);
    auto* browse = new QPushButton(QObject::tr("Browse…"));
    row->addWidget(path, 1);
    row->addWidget(browse);
    form->addRow(caption, row);
    QObject::connect(browse, &QPushButton::clicked, path, [path, folders, caption] {
        auto* picker = new QFileDialog(path->window(), caption, path->text());
        picker->setAttribute(Qt::WA_DeleteOnClose);
        picker->setFileMode(folders ? QFileDialog::Directory : QFileDialog::ExistingFile);
        QObject::connect(picker, &QFileDialog::fileSelected, path, &QLineEdit::setText);
        picker->open();
    });
    return path;
}

}  // namespace

void chooseComparison(QWidget* parent, ComparisonKind kind, const QString& initial, const ComparisonHooks& hooks) {
    auto* dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    const bool folders = kind == ComparisonKind::Folders;
    dialog->setWindowTitle(folders ? QObject::tr("Compare Folders") : QObject::tr("Compare Files"));
    auto* layout = new QFormLayout(dialog);
    auto* left = pathRow(layout, QObject::tr("Left"), folders ? initial : QString(), folders);
    auto* right = pathRow(layout, QObject::tr("Right"), folders ? QString() : initial, folders);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    auto* compare = buttons->addButton(QObject::tr("Compare"), QDialogButtonBox::AcceptRole);
    const auto update = [left, right, compare] {
        compare->setEnabled(!left->text().isEmpty() && !right->text().isEmpty());
    };
    update();
    for (auto* edit : {left, right}) {
        QObject::connect(edit, &QLineEdit::textChanged, dialog, update);
    }
    layout->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, [dialog, kind, left, right, hooks, parent] {
        showComparison(parent, kind, left->text(), right->text(), hooks);
        dialog->accept();
    });
    dialog->resize(scaled(kPickerWidth), dialog->sizeHint().height());
    dialog->show();
}

void showComparison(QWidget* parent, ComparisonKind kind, const QString& left, const QString& right, const ComparisonHooks& hooks) {
    QDialog* dialog = nullptr;
    if (kind == ComparisonKind::Folders) {
        dialog = new FolderDialog(parent, left, right, hooks);
    } else {
        dialog = new FileComparisonDialog(parent, left, right, hooks);
    }
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->resize(scaled(kWidth), scaled(kHeight));
    dialog->show();
}

}  // namespace je
